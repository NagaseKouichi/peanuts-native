#include "nvn_d3d12.h"
#include "nvn_obj.h"
#include "texture_blit_vertex_dxil.h"
#include "texture_blit_fragment_dxil.h"
extern "C" {
#include "nvn_deswizzle.h"
}

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nvn_d3d12 {
namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT result, const char *operation)
{
    if (SUCCEEDED(result)) return;
    char message[120];
    std::snprintf(message, sizeof(message), "%s failed (0x%08x)", operation,
                  static_cast<unsigned>(result));
    throw std::runtime_error(message);
}

ComPtr<ID3D12Device> create_device(IDXGIFactory1 *factory)
{
    for (UINT index = 0; ; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        HRESULT result = factory->EnumAdapters1(index, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) break;
        check(result, "EnumAdapters1");
        DXGI_ADAPTER_DESC1 desc{};
        check(adapter->GetDesc1(&desc), "GetDesc1");
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        ComPtr<ID3D12Device> device;
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                        IID_PPV_ARGS(&device))))
            return device;
    }
    throw std::runtime_error("No hardware D3D12 adapter");
}

template<class Payload>
Payload read_payload(std::span<const std::byte> bytes)
{
    if (bytes.size() != sizeof(Payload) && bytes.size() != ((sizeof(Payload) + 7) & ~size_t{7}))
        throw std::runtime_error("Invalid NVN record size " + std::to_string(bytes.size()) +
                                 " for payload " + std::to_string(sizeof(Payload)));
    Payload value;
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}

struct Buffer {
    std::span<std::byte> guest;
    ComPtr<ID3D12Resource> gpu, upload, readback;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
};

struct UploadPage {
    ComPtr<ID3D12Resource> resource;
    std::byte *memory = nullptr;
    size_t size = 0, used = 0;
};

struct DescriptorPage {
    ComPtr<ID3D12DescriptorHeap> views, samplers;
    UINT view_count = 0, sampler_count = 0;
    UINT views_used = 0, samplers_used = 0;
};

struct ColorTarget {
    std::span<std::byte> rgba;
    ComPtr<ID3D12Resource> gpu, readback;
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    bool touched = false;
    bool ready = false;
};

struct Texture {
    ComPtr<ID3D12Resource> gpu;
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    uint64_t size = 0, row_bytes = 0;
    uint64_t handle = 0;
    unsigned rows = 0;
    bool ready = false, uploaded = false;
};

struct GraphicsProgram {
    std::array<ComPtr<ID3D12PipelineState>, 3> pipelines;
    bool textured;
};

enum BlendMode { opaque, straight_alpha, premultiplied_alpha };

struct DrawRegion {
    p_viewports viewport{};
    p_scissor scissor{};
    p_depth_range depth{0, 1};
    bool scissor_set = false, lower_left = false;
};

struct ReplayState {
    const prog_t *compute = nullptr;
    const prog_t *graphics = nullptr;
    uint64_t target = 0;
    std::array<std::array<uint64_t, 128>, 6> texture_handles{};
    dpool_t texture_pool{}, sampler_pool{};
    p_bind_vattr attributes{};
    p_bind_vstream streams{};
    std::array<NVNbufferRange, 16> vertex_buffers{};
    std::array<std::array<NVNbufferRange, 16>, 6> uniform_buffers{};
    color_st color{0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS};
    blend_st blend{};
    chmask_st channels{0xffffffff};
    poly_st polygon{NVN_FACE_NONE, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0};
    ms_st samples{};
    ds_st depth_stencil{};
    p_poly_offset offset{};
    p_blend_color blend_color{};
    p_bind_buf storage{};
    p_prim_restart restart{};
    std::array<std::array<int, 3>, 2> stencil{{{255, 255, 0}, {255, 255, 0}}};
    DrawRegion region{};
    bool draw_enabled = true, depth_clamp = false, discard = false;
    float alpha_ref = 0;

    ReplayState()
    {
        blend.src_rgb = blend.src_a = NVN_BLEND_FUNC_ONE;
        blend.dst_rgb = blend.dst_a = NVN_BLEND_FUNC_ZERO;
        blend.eq_rgb = blend.eq_a = NVN_BLEND_EQUATION_ADD;
    }
};

struct FrameTiming {
    bool active = std::getenv("DM_HORIZON_TIMING") != nullptr;
    int64_t first = 0, encode = 0, submit_wait = 0, present_wait = 0, dxgi = 0;
    unsigned frames = 0, submits = 0, draws = 0, heaps = 0;
    uint64_t upload = 0;
    unsigned targets = 0, textures = 0, uploads = 0, releases = 0;
    int64_t target_cost = 0, texture_cost = 0, upload_cost = 0, release_cost = 0;

    int64_t now() const
    {
        LARGE_INTEGER counter{};
        if (active) QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    void frame()
    {
        if (!active) return;
        const auto stamp = now();
        if (!first) first = stamp;
        if (++frames < 120) return;
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        const auto ms = [&](int64_t value) { return 1000.0 * value / frequency.QuadPart / frames; };
        std::printf("[timing] %.2f ms/frame, graphics record %.2f ms, submit/fence %.2f ms, present copy/fence %.2f ms, DXGI Present %.2f ms, %u submits, %u draws, %u descriptor heaps, %.2f MiB upload per frame\n",
                    ms(stamp - first), ms(encode), ms(submit_wait), ms(present_wait), ms(dxgi),
                    submits / frames, draws / frames, heaps / frames, double(upload) / frames / (1024 * 1024));
        std::printf("[timing] Per frame: %.1f targets (%.2f ms), %.1f sampled textures (%.2f ms), %.1f texture uploads (%.2f ms), %.1f texture releases (%.2f ms)\n",
                    double(targets) / frames, ms(target_cost), double(textures) / frames, ms(texture_cost),
                    double(uploads) / frames, ms(upload_cost), double(releases) / frames, ms(release_cost));
        std::fflush(stdout);
        *this = FrameTiming{};
        first = stamp;
    }
};

struct GuestPipelineKey {
    std::array<uint32_t, 16> attributes{};
    std::array<uint32_t, 16> divisors{};
    uint64_t blend = 0;
    uint32_t color = 0, polygon = 0, mask = 0;
    bool depth_clamp = false, lower_left = false;
    auto operator<=>(const GuestPipelineKey &) const = default;
};

struct GuestProgram {
    GraphicsShader vertex, fragment;
    ComPtr<ID3D12RootSignature> root;
    std::map<GuestPipelineKey, ComPtr<ID3D12PipelineState>> pipelines;
};

struct GuestBinding {
    dmsh_vk_bind binding;
    const GraphicsShader *shader;
    int stage;
};

BlendMode blend_mode(const color_st &color, const blend_st &blend)
{
    if (!(color.blend_en & 1)) return opaque;
    if (blend.eq_rgb == NVN_BLEND_EQUATION_ADD && blend.eq_a == NVN_BLEND_EQUATION_ADD &&
        blend.src_a == NVN_BLEND_FUNC_ONE) {
        if (blend.dst_rgb == NVN_BLEND_FUNC_ZERO && blend.dst_a == NVN_BLEND_FUNC_ZERO &&
            blend.src_rgb == NVN_BLEND_FUNC_ONE) return opaque;
        if (blend.dst_rgb == NVN_BLEND_FUNC_ONE_MINUS_SRC_ALPHA &&
            blend.dst_a == NVN_BLEND_FUNC_ONE_MINUS_SRC_ALPHA) {
            if (blend.src_rgb == NVN_BLEND_FUNC_SRC_ALPHA) return straight_alpha;
            if (blend.src_rgb == NVN_BLEND_FUNC_ONE) return premultiplied_alpha;
        }
    }
    throw std::runtime_error("Unsupported NVN blend factors");
}

DXGI_FORMAT texture_format(int format)
{
    switch (format) {
    case NVN_FORMAT_R8: return DXGI_FORMAT_R8_UNORM;
    case NVN_FORMAT_RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case NVN_FORMAT_BPTC_UNORM: return DXGI_FORMAT_BC7_UNORM;
    case NVN_FORMAT_BPTC_UNORM_SRGB: return DXGI_FORMAT_BC7_UNORM_SRGB;
    default: throw std::invalid_argument("Unsupported NVN texture format");
    }
}

DXGI_FORMAT vertex_format(unsigned format)
{
    switch (format) {
    case NVN_FORMAT_R32F: return DXGI_FORMAT_R32_FLOAT;
    case NVN_FORMAT_R32UI: return DXGI_FORMAT_R32_UINT;
    case NVN_FORMAT_R32I: return DXGI_FORMAT_R32_SINT;
    case NVN_FORMAT_RG32F: return DXGI_FORMAT_R32G32_FLOAT;
    case NVN_FORMAT_RG32UI: return DXGI_FORMAT_R32G32_UINT;
    case NVN_FORMAT_RG32I: return DXGI_FORMAT_R32G32_SINT;
    case NVN_FORMAT_RGB32F: return DXGI_FORMAT_R32G32B32_FLOAT;
    case NVN_FORMAT_RGB32UI: return DXGI_FORMAT_R32G32B32_UINT;
    case NVN_FORMAT_RGB32I: return DXGI_FORMAT_R32G32B32_SINT;
    case NVN_FORMAT_RGBA32F: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case NVN_FORMAT_RGBA32UI: return DXGI_FORMAT_R32G32B32A32_UINT;
    case NVN_FORMAT_RGBA32I: return DXGI_FORMAT_R32G32B32A32_SINT;
    case NVN_FORMAT_R16F: return DXGI_FORMAT_R16_FLOAT;
    case NVN_FORMAT_RG16F: return DXGI_FORMAT_R16G16_FLOAT;
    case NVN_FORMAT_RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case NVN_FORMAT_RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case NVN_FORMAT_RGBA8SN: return DXGI_FORMAT_R8G8B8A8_SNORM;
    case NVN_FORMAT_RGBA8UI: return DXGI_FORMAT_R8G8B8A8_UINT;
    case NVN_FORMAT_RGBA8I: return DXGI_FORMAT_R8G8B8A8_SINT;
    default: throw std::runtime_error("Unsupported NVN vertex format " + std::to_string(format));
    }
}

uintptr_t binding_address(const dpool_t &pool, unsigned index)
{
    if (!pool.pool || pool.n <= 0 || index >= static_cast<unsigned>(pool.n))
        throw std::runtime_error("NVN descriptor outside the bound pool");
    return reinterpret_cast<uintptr_t>(pool.pool->mem) + pool.off + uint64_t(index) * 32;
}

D3D12_TEXTURE_ADDRESS_MODE address_mode(unsigned mode)
{
    switch (mode) {
    case NVN_WRAP_MODE_REPEAT: return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case NVN_WRAP_MODE_MIRRORED_REPEAT: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case NVN_WRAP_MODE_CLAMP_TO_EDGE: return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    case NVN_WRAP_MODE_CLAMP_TO_BORDER: return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    case NVN_WRAP_MODE_MIRROR_CLAMP_TO_EDGE: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE;
    default: throw std::runtime_error("Unsupported NVN sampler wrap mode " + std::to_string(mode));
    }
}

D3D12_BLEND blend_factor(unsigned factor, bool alpha)
{
    switch (factor) {
    case NVN_BLEND_FUNC_ZERO: return D3D12_BLEND_ZERO;
    case NVN_BLEND_FUNC_ONE: return D3D12_BLEND_ONE;
    case NVN_BLEND_FUNC_SRC_COLOR: return alpha ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_SRC_COLOR;
    case NVN_BLEND_FUNC_ONE_MINUS_SRC_COLOR: return alpha ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_INV_SRC_COLOR;
    case NVN_BLEND_FUNC_DST_COLOR: return alpha ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_DEST_COLOR;
    case NVN_BLEND_FUNC_ONE_MINUS_DST_COLOR: return alpha ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_INV_DEST_COLOR;
    case NVN_BLEND_FUNC_SRC_ALPHA: return D3D12_BLEND_SRC_ALPHA;
    case NVN_BLEND_FUNC_ONE_MINUS_SRC_ALPHA: return D3D12_BLEND_INV_SRC_ALPHA;
    case NVN_BLEND_FUNC_DST_ALPHA: return D3D12_BLEND_DEST_ALPHA;
    case NVN_BLEND_FUNC_ONE_MINUS_DST_ALPHA: return D3D12_BLEND_INV_DEST_ALPHA;
    case NVN_BLEND_FUNC_SRC_ALPHA_SATURATE: return alpha ? D3D12_BLEND_ONE : D3D12_BLEND_SRC_ALPHA_SAT;
    default: throw std::runtime_error("Unsupported NVN blend factor " + std::to_string(factor));
    }
}

D3D12_BLEND_OP blend_operation(unsigned op)
{
    switch (op) {
    case NVN_BLEND_EQUATION_ADD: return D3D12_BLEND_OP_ADD;
    case NVN_BLEND_EQUATION_SUB: return D3D12_BLEND_OP_SUBTRACT;
    case NVN_BLEND_EQUATION_REVERSE_SUB: return D3D12_BLEND_OP_REV_SUBTRACT;
    case NVN_BLEND_EQUATION_MIN: return D3D12_BLEND_OP_MIN;
    case NVN_BLEND_EQUATION_MAX: return D3D12_BLEND_OP_MAX;
    default: throw std::runtime_error("Unsupported NVN blend equation " + std::to_string(op));
    }
}

ComPtr<ID3D12RootSignature> root_signature(ID3D12Device *device,
                                           const D3D12_ROOT_SIGNATURE_DESC &desc)
{
    ComPtr<ID3DBlob> blob;
    check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr),
          "Serialize root signature");
    ComPtr<ID3D12RootSignature> root;
    check(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                      IID_PPV_ARGS(&root)), "Create root signature");
    return root;
}

} // namespace

class Replay::Device {
public:
    Device();
    void add_buffer(std::span<std::byte> memory);
    void add_compute_program(const void *program, std::span<const std::byte> dxil);
    void add_color_target(uint64_t serial, uint32_t width, uint32_t height, std::span<std::byte> rgba);
    void remove_color_target(uint64_t serial)
    {
        const auto start = timing_.now();
        targets_.erase(serial);
        if (auto texture = textures_.find(serial); texture != textures_.end()) {
            if (texture->second.handle) texture_handles_.erase(texture->second.handle);
            textures_.erase(texture);
        }
        ++timing_.releases;
        timing_.release_cost += timing_.now() - start;
    }
    bool has_color_target(uint64_t serial) const { return targets_.contains(serial); }
    void add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width, uint32_t height,
                     uint16_t levels = 1);
    void add_graphics_program(const void *program, std::span<const std::byte> vertex,
                              std::span<const std::byte> fragment, bool textured);
    void set_guest_access(GuestAccess access) { guest_access_ = access; }
    void add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment)
    {
        guest_programs_.insert_or_assign(serial, GuestProgram{vertex, fragment, {}, {}});
    }
    void remove_guest_graphics(uint64_t serial) { guest_programs_.erase(serial); }
    void submit(std::span<const std::span<const std::byte>> records, bool lower_left,
                uintptr_t queue, size_t &list_index);
    void forget_queue(uintptr_t queue) { queues_.erase(queue); }
    void attach_window(HWND hwnd, uint32_t width, uint32_t height);
    void detach_window() { swap_.Reset(); }
    void present(uint64_t serial, unsigned interval, bool lower_left);
    std::vector<std::byte> read_color_target(uint64_t serial);

private:
    ComPtr<ID3D12Resource> buffer(uint64_t size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state,
                                  D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE);
    Buffer &resolve(uint64_t address, uint64_t size, uint64_t &offset);
    void transition(Buffer &buffer, D3D12_RESOURCE_STATES state);
    void transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
    void begin();
    void execute();
    void replay(std::span<const std::byte> records, ReplayState &state);
    void copy(const p_copy_b2b &copy);
    void fill(const p_clear_buf &fill);
    void dispatch(const p_dispatch &command, ID3D12PipelineState *pipeline, const p_bind_buf &binding);
    uint64_t select_target(std::span<const std::byte> payload);
    void clear_texture(std::span<const std::byte> payload);
    void copy_texture(std::span<const std::byte> payload);
    void copy_textures(std::span<const std::byte> payload);
    void blit_texture(ID3D12Resource *source, D3D12_RESOURCE_STATES before, ColorTarget &destination,
                      const NVNcopyRegion &source_region, const NVNcopyRegion &destination_region,
                      bool linear, bool flip_y = false);
    void upload_texture(Texture &texture, const tex_t &object);
    void draw(std::span<const std::byte> payload, bool indexed, const GraphicsProgram *program,
              ColorTarget *target, Texture *texture, BlendMode blend, const DrawRegion &region);
    void draw_guest(std::span<const std::byte> payload, bool indexed, ColorTarget &target, const ReplayState &state);
    void set_draw_region(ColorTarget &target, const DrawRegion &region);
    void emit_draw(std::span<const std::byte> payload, bool indexed, bool guest);
    D3D12_GPU_VIRTUAL_ADDRESS upload_bytes(std::span<const std::byte> data, bool constant);
    std::span<const std::byte> guest_bytes(uint64_t address, uint64_t size);
    void copy_color_to_readback(ColorTarget &target);
    DescriptorPage &reserve_descriptors(UINT views, UINT samplers);

    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12Fence> fence_;
    ComPtr<IDXGISwapChain3> swap_;
    std::array<ComPtr<ID3D12DescriptorHeap>, 2> backbuffer_rtvs_;
    ComPtr<ID3D12RootSignature> compute_root_, graphics_root_;
    std::array<ComPtr<ID3D12RootSignature>, 2> blit_roots_;
    std::array<ComPtr<ID3D12PipelineState>, 2> blit_pipelines_;
    std::unordered_map<const void *, ComPtr<ID3D12PipelineState>> compute_programs_;
    std::unordered_map<const void *, GraphicsProgram> graphics_programs_;
    std::unordered_map<uint64_t, GuestProgram> guest_programs_;
    GuestAccess guest_access_{};
    std::unordered_map<uint64_t, ColorTarget> targets_;
    std::unordered_map<uint64_t, Texture> textures_;
    std::unordered_map<uint64_t, uint64_t> texture_handles_;
    std::map<std::pair<uint64_t, uint64_t>, bool> traced_render_targets_;
    std::unordered_map<uintptr_t, ReplayState> queues_;
    std::vector<Buffer> buffers_;
    std::vector<UploadPage> upload_pages_;
    std::vector<DescriptorPage> descriptor_pages_;
    size_t descriptor_page_ = 0;
    ID3D12DescriptorHeap *bound_views_ = nullptr;
    std::vector<ComPtr<ID3D12Resource>> temporary_;
    std::vector<ComPtr<ID3D12DescriptorHeap>> descriptors_;
    uint64_t fence_value_ = 0;
    bool usable_ = true;
    FrameTiming timing_;
};

Replay::Device::Device()
{
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory_)), "CreateDXGIFactory1");
    device_ = create_device(factory_.Get());
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    check(device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue");
    check(device_->CreateCommandAllocator(desc.Type, IID_PPV_ARGS(&allocator_)),
          "CreateCommandAllocator");
    check(device_->CreateCommandList(0, desc.Type, allocator_.Get(), nullptr, IID_PPV_ARGS(&list_)),
          "CreateCommandList");
    check(list_->Close(), "Close command list");
    check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence");

    D3D12_DESCRIPTOR_RANGE range{};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER binding{};
    binding.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    binding.DescriptorTable = {1, &range};
    binding.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.NumParameters = 1;
    root.pParameters = &binding;
    compute_root_ = root_signature(device_.Get(), root);
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    binding.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    root.NumStaticSamplers = 1;
    root.pStaticSamplers = &sampler;
    graphics_root_ = root_signature(device_.Get(), root);
}

ComPtr<ID3D12Resource> Replay::Device::buffer(uint64_t size, D3D12_HEAP_TYPE heap_type,
                                            D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = heap_type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    ComPtr<ID3D12Resource> resource;
    check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                           IID_PPV_ARGS(&resource)), "CreateCommittedResource");
    return resource;
}

void Replay::Device::add_buffer(std::span<std::byte> memory)
{
    const auto base = reinterpret_cast<uintptr_t>(memory.data());
    if (memory.empty() || memory.size() > std::numeric_limits<uintptr_t>::max() - base)
        throw std::invalid_argument("Invalid NVN buffer range");
    for (const auto &other : buffers_) {
        const auto other_base = reinterpret_cast<uintptr_t>(other.guest.data());
        if (base < other_base + other.guest.size() && other_base < base + memory.size())
            throw std::invalid_argument("Overlapping NVN buffer ranges");
    }
    buffers_.push_back({
        memory,
        buffer(memory.size(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON,
               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),
        buffer(memory.size(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ),
        buffer(memory.size(), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST),
    });
}

void Replay::Device::add_compute_program(const void *program, std::span<const std::byte> dxil)
{
    if (!program || dxil.empty()) throw std::invalid_argument("Invalid NVN compute program");
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = compute_root_.Get();
    desc.CS = {dxil.data(), dxil.size()};
    ComPtr<ID3D12PipelineState> pipeline;
    check(device_->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline)),
          "Create NVN compute pipeline");
    compute_programs_.insert_or_assign(program, std::move(pipeline));
}

void Replay::Device::add_color_target(uint64_t serial, uint32_t width, uint32_t height,
                                      std::span<std::byte> rgba)
{
    const auto start = timing_.now();
    constexpr auto limit = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!serial || !width || !height || width > limit || height > limit ||
        (!rgba.empty() && rgba.size() != uint64_t(width) * height * 4))
        throw std::invalid_argument("Invalid NVN RGBA8 render target");
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ColorTarget target{};
    target.rgba = rgba;
    check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                           D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                           IID_PPV_ARGS(&target.gpu)), "Create NVN color target");
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = 1;
    check(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&target.heap)), "Create RTV heap");
    device_->CreateRenderTargetView(target.gpu.Get(), nullptr, target.heap->GetCPUDescriptorHandleForHeapStart());
    uint64_t total_size;
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &target.footprint, nullptr, nullptr, &total_size);
    if (!rgba.empty())
        target.readback = buffer(total_size, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    targets_.insert_or_assign(serial, std::move(target));
    ++timing_.targets;
    timing_.target_cost += timing_.now() - start;
}

void Replay::Device::add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width,
                                 uint32_t height, uint16_t levels)
{
    const auto start = timing_.now();
    constexpr auto limit = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!serial || !width || !height || width > limit || height > limit ||
        !levels || levels > std::bit_width(std::max(width, height)) ||
        textures_.contains(serial) || (handle && texture_handles_.contains(handle)))
        throw std::invalid_argument("Invalid NVN texture registration");
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = desc.SampleDesc.Count = 1;
    desc.MipLevels = levels;
    desc.Format = texture_format(format);
    Texture texture;
    texture.handle = handle;
    check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&texture.gpu)),
          "Create NVN sampled texture");
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &texture.footprint, &texture.rows,
                                  &texture.row_bytes, &texture.size);
    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
    descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    descriptors.NumDescriptors = 1;
    descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    check(device_->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&texture.heap)), "Create SRV heap");
    device_->CreateShaderResourceView(texture.gpu.Get(), nullptr,
                                      texture.heap->GetCPUDescriptorHandleForHeapStart());
    textures_.emplace(serial, std::move(texture));
    try {
        if (handle) texture_handles_.emplace(handle, serial);
    } catch (...) {
        textures_.erase(serial);
        throw;
    }
    ++timing_.textures;
    timing_.texture_cost += timing_.now() - start;
}

void Replay::Device::add_graphics_program(const void *program, std::span<const std::byte> vertex,
                                          std::span<const std::byte> fragment, bool textured)
{
    if (!program || vertex.empty() || fragment.empty())
        throw std::invalid_argument("Invalid NVN graphics program");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = graphics_root_.Get();
    desc.VS = {vertex.data(), vertex.size()};
    desc.PS = {fragment.data(), fragment.size()};
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    GraphicsProgram graphics{};
    graphics.textured = textured;
    auto &blend = desc.BlendState.RenderTarget[0];
    blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlendAlpha = blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha = blend.BlendOp = D3D12_BLEND_OP_ADD;
    for (auto mode : {opaque, straight_alpha, premultiplied_alpha}) {
        blend.BlendEnable = mode != opaque;
        blend.SrcBlend = mode == straight_alpha ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE;
        check(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&graphics.pipelines[mode])),
              "Create NVN graphics pipeline");
    }
    graphics_programs_.insert_or_assign(program, std::move(graphics));
}

Buffer &Replay::Device::resolve(uint64_t address, uint64_t size, uint64_t &offset)
{
    for (auto &buffer : buffers_) {
        const auto base = reinterpret_cast<uintptr_t>(buffer.guest.data());
        if (address < base) continue;
        const auto delta = address - base;
        if (delta <= buffer.guest.size() && size <= buffer.guest.size() - delta) {
            offset = delta;
            return buffer;
        }
    }
    throw std::out_of_range("NVN buffer access outside registered memory");
}

void Replay::Device::transition(Buffer &buffer, D3D12_RESOURCE_STATES state)
{
    if (buffer.state == state) return;
    transition(buffer.gpu.Get(), buffer.state, state);
    buffer.state = state;
}

void Replay::Device::transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                                D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list_->ResourceBarrier(1, &barrier);
}

void Replay::Device::copy(const p_copy_b2b &command)
{
    if (command.size == 0) return;
    uint64_t source_offset, destination_offset;
    auto &source = resolve(command.src, command.size, source_offset);
    auto &destination = resolve(command.dst, command.size, destination_offset);
    transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12Resource *copy_source = source.gpu.Get();
    if (&source == &destination) {
        auto scratch = buffer(command.size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyBufferRegion(scratch.Get(), 0, copy_source, source_offset, command.size);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {scratch.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                              D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
        list_->ResourceBarrier(1, &barrier);
        copy_source = scratch.Get();
        source_offset = 0;
        temporary_.push_back(std::move(scratch));
    }
    transition(destination, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyBufferRegion(destination.gpu.Get(), destination_offset, copy_source, source_offset,
                            command.size);
}

void Replay::Device::fill(const p_clear_buf &command)
{
    if (command.size == 0) return;
    if ((command.addr | command.size) % alignof(uint32_t))
        throw std::runtime_error("Unaligned NVN ClearBuffer");
    uint64_t offset;
    auto &destination = resolve(command.addr, command.size, offset);
    auto upload = buffer(command.size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void *mapped;
    D3D12_RANGE no_read{};
    check(upload->Map(0, &no_read, &mapped), "Map clear buffer source");
    auto *bytes = static_cast<std::byte *>(mapped);
    for (uint64_t i = 0; i < command.size; i += sizeof(command.value))
        std::memcpy(bytes + i, &command.value, sizeof(command.value));
    upload->Unmap(0, nullptr);
    transition(destination, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyBufferRegion(destination.gpu.Get(), offset, upload.Get(), 0, command.size);
    temporary_.push_back(std::move(upload));
}

void Replay::Device::dispatch(const p_dispatch &command, ID3D12PipelineState *pipeline,
                              const p_bind_buf &binding)
{
    constexpr int limit = D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION;
    if (command.ind || command.x < 0 || command.y < 0 || command.z < 0 ||
        command.x > limit || command.y > limit || command.z > limit)
        throw std::runtime_error("Unsupported NVN dispatch dimensions or indirect arguments");
    if (!command.x || !command.y || !command.z) return;
    if (!pipeline || !binding.size || binding.size % 4 ||
        binding.size / 4 > std::numeric_limits<UINT>::max())
        throw std::runtime_error("NVN dispatch needs a compute program and raw storage buffer");
    uint64_t offset;
    auto &storage = resolve(binding.addr, binding.size, offset);
    if (offset % D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT)
        throw std::runtime_error("Unaligned NVN compute storage buffer");

    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap_desc.NumDescriptors = 1;
    heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ComPtr<ID3D12DescriptorHeap> heap;
    check(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&heap)), "Create compute descriptors");
    D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R32_TYPELESS;
    view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    view.Buffer.FirstElement = offset / 4;
    view.Buffer.NumElements = static_cast<UINT>(binding.size / 4);
    view.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    device_->CreateUnorderedAccessView(storage.gpu.Get(), nullptr, &view,
                                       heap->GetCPUDescriptorHandleForHeapStart());

    if (storage.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = storage.gpu.Get();
        list_->ResourceBarrier(1, &barrier);
    } else {
        transition(storage, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    ID3D12DescriptorHeap *heaps[] = {heap.Get()};
    list_->SetDescriptorHeaps(1, heaps);
    bound_views_ = nullptr;
    list_->SetComputeRootSignature(compute_root_.Get());
    list_->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
    list_->SetPipelineState(pipeline);
    list_->Dispatch(command.x, command.y, command.z);
    descriptors_.push_back(std::move(heap));
}

uint64_t Replay::Device::select_target(std::span<const std::byte> payload)
{
    constexpr size_t snapshot_offset = (sizeof(p_set_rt) + 7) & ~size_t(7);
    if (payload.size() < snapshot_offset + sizeof(tex_t))
        throw std::runtime_error("Missing NVN render target snapshot");
    const auto bindings = read_payload<p_set_rt>(payload.first(sizeof(p_set_rt)));
    const auto snapshot = payload.subspan(snapshot_offset, sizeof(tex_t));
    if (bindings.n != 1 || bindings.depth || bindings.has_cview[0] ||
        reinterpret_cast<const std::byte *>(bindings.color[0]) != snapshot.data())
        throw std::runtime_error("Unsupported NVN render target binding");
    const auto texture = read_payload<tex_t>(snapshot);
    auto target = targets_.find(texture.serial);
    if (texture.magic != MAGIC('T', 'E', 'X', 0) || texture.d.format != NVN_FORMAT_RGBA8 ||
        texture.d.samples > 1 || target == targets_.end() ||
        texture.d.width != target->second.footprint.Footprint.Width ||
        texture.d.height != target->second.footprint.Footprint.Height)
        throw std::runtime_error("Unregistered or incompatible NVN color target");
    return texture.serial;
}

void Replay::Device::clear_texture(std::span<const std::byte> payload)
{
    constexpr size_t offset = (sizeof(p_clear_tex) + 7) & ~size_t{7};
    if (payload.size() != offset + sizeof(tex_t))
        throw std::runtime_error("Invalid NVN texture clear record");
    const auto clear = read_payload<p_clear_tex>(payload.first(sizeof(p_clear_tex)));
    if (reinterpret_cast<const std::byte *>(clear.tex) != payload.data() + offset)
        throw std::runtime_error("Invalid NVN texture clear snapshot");
    if (!(clear.mask & D3D12_COLOR_WRITE_ENABLE_ALL)) return;

    const auto object = read_payload<tex_t>(payload.subspan(offset));
    const auto target = targets_.find(object.serial);
    const auto &view = clear.view;
    const auto &region = clear.r;
    if (target == targets_.end() || clear.is_uint || clear.mask != D3D12_COLOR_WRITE_ENABLE_ALL ||
        (clear.has_view && ((view.set_levels && view.base_level) ||
                           (view.set_layers && view.min_layer) ||
                           (view.set_format && view.format != object.d.format))) ||
        region.zoffset || region.depth != 1)
        throw std::runtime_error("Unsupported NVN texture clear layout, format " +
                                 std::to_string(object.d.format) + ", mask " + std::to_string(clear.mask));
    const auto &image = target->second.footprint.Footprint;
    const auto right = int64_t(region.xoffset) + region.width;
    const auto bottom = int64_t(region.yoffset) + region.height;
    if (region.xoffset < 0 || region.yoffset < 0 || region.width < 0 || region.height < 0 ||
        right > image.Width || bottom > image.Height)
        throw std::runtime_error("Invalid NVN texture clear region");
    if (!region.width || !region.height) return;
    const D3D12_RECT rectangle{region.xoffset, region.yoffset, static_cast<LONG>(right), static_cast<LONG>(bottom)};
    list_->ClearRenderTargetView(target->second.heap->GetCPUDescriptorHandleForHeapStart(), clear.c.f, 1, &rectangle);
    target->second.touched = true;
}

void Replay::Device::copy_texture(std::span<const std::byte> payload)
{
    constexpr size_t snapshot_offset = (sizeof(p_copy_b2t) + 7) & ~size_t(7);
    if (payload.size() != snapshot_offset + sizeof(tex_t))
        throw std::runtime_error("Invalid NVN buffer-to-texture record");
    const auto command = read_payload<p_copy_b2t>(payload.first(sizeof(p_copy_b2t)));
    const auto snapshot = payload.subspan(snapshot_offset);
    if (reinterpret_cast<const std::byte *>(command.tex) != snapshot.data() ||
        command.has_view || command.flags || command.r.xoffset || command.r.yoffset ||
        command.r.zoffset || command.r.depth != 1)
        throw std::runtime_error("Unsupported NVN buffer-to-texture region");
    const auto object = read_payload<tex_t>(snapshot);
    auto &texture = textures_.at(object.serial);
    const auto &layout = texture.footprint.Footprint;
    if (object.magic != MAGIC('T', 'E', 'X', 0) || object.d.target != NVN_TEXTURE_TARGET_2D ||
        object.d.levels != 1 || object.d.samples > 1 || texture_format(object.d.format) != layout.Format ||
        layout.Width != object.d.width || layout.Height != object.d.height ||
        command.r.width != static_cast<int>(layout.Width) ||
        command.r.height != static_cast<int>(layout.Height))
        throw std::runtime_error("Unsupported NVN sampled texture layout");
    uint64_t source_offset;
    auto &source = resolve(command.src, texture.row_bytes * texture.rows, source_offset);
    transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
    auto packed = buffer(texture.size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    for (unsigned row = 0; row < texture.rows; ++row) {
        list_->CopyBufferRegion(packed.Get(), texture.footprint.Offset + uint64_t(row) * layout.RowPitch,
                                source.gpu.Get(), source_offset + row * texture.row_bytes, texture.row_bytes);
    }
    transition(packed.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(texture.gpu.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = packed.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = texture.footprint;
    dst.pResource = texture.gpu.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list_->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    transition(texture.gpu.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    texture.uploaded = true;
    temporary_.push_back(std::move(packed));
}

void Replay::Device::upload_texture(Texture &texture, const tex_t &object)
{
    const auto start = timing_.now();
    const auto desc = texture.gpu->GetDesc();
    const auto levels = desc.MipLevels;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(levels);
    uint64_t upload_size;
    device_->GetCopyableFootprints(&desc, 0, levels, 0, footprints.data(), nullptr, nullptr, &upload_size);
    const bool linear = object.d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET);
    const auto stride = object.d.stride ? uint64_t(object.d.stride) : object.L.layer_size / object.d.height;
    if (!object.mem || levels != object.d.levels || (linear && (levels != 1 || stride < texture.row_bytes ||
            (texture.rows - 1) * stride + texture.row_bytes > object.L.size)))
        throw std::runtime_error("Invalid NVN CPU texture storage");
    auto upload = buffer(upload_size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void *memory;
    const D3D12_RANGE no_read{};
    check(upload->Map(0, &no_read, &memory), "Map NVN texture upload");
    bool decoded = true;
    for (unsigned level = 0; level < levels; ++level) {
        const auto &footprint = footprints[level];
        const auto pitch = footprint.Footprint.RowPitch;
        auto *data = static_cast<uint8_t *>(memory) + footprint.Offset;
        if (linear) {
            for (unsigned row = 0; row < texture.rows; ++row)
                std::memcpy(data + row * size_t(pitch), object.mem + row * stride, texture.row_bytes);
        } else if (nvn_deswizzle(&object.d, level, 0, object.mem, data, pitch)) {
            decoded = false;
            break;
        }
    }
    upload->Unmap(0, nullptr);
    if (!decoded) throw std::runtime_error("Unsupported NVN block-linear texture");
    D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
    source.pResource = upload.Get();
    source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.pResource = texture.gpu.Get();
    transition(destination.pResource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    for (UINT level = 0; level < levels; ++level) {
        source.PlacedFootprint = footprints[level];
        destination.SubresourceIndex = level;
        list_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    }
    transition(destination.pResource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    temporary_.push_back(std::move(upload));
    ++timing_.uploads;
    timing_.upload_cost += timing_.now() - start;
}

void Replay::Device::copy_textures(std::span<const std::byte> payload)
{
    constexpr size_t offset = (sizeof(p_copy_t2t) + 7) & ~size_t{7};
    if (payload.size() != offset + 2 * sizeof(tex_t))
        throw std::runtime_error("Invalid NVN image copy record");
    const auto copy = read_payload<p_copy_t2t>(payload.first(sizeof(p_copy_t2t)));
    const auto snapshots = payload.subspan(offset);
    if (reinterpret_cast<const std::byte *>(copy.src) != snapshots.data() ||
        reinterpret_cast<const std::byte *>(copy.dst) != snapshots.data() + sizeof(tex_t))
        throw std::runtime_error("Invalid NVN image copy snapshots");
    const auto source = read_payload<tex_t>(snapshots.first(sizeof(tex_t)));
    const auto destination = read_payload<tex_t>(snapshots.subspan(sizeof(tex_t)));
    const auto valid = [](const tex_t &object, const view_t &view, bool has_view, const NVNcopyRegion &r) {
        return object.magic == MAGIC('T', 'E', 'X', 0) && object.serial &&
            object.d.target == NVN_TEXTURE_TARGET_2D && object.d.levels == 1 && object.d.samples <= 1 &&
            (!has_view || ((!view.set_levels || view.base_level == 0) &&
                           (!view.set_layers || view.min_layer == 0) &&
                           (!view.set_format || view.format == object.d.format))) &&
            !r.zoffset && r.depth >= 0 && r.depth <= 1 &&
            r.xoffset >= 0 && r.yoffset >= 0 && r.width >= 0 && r.height >= 0 &&
            int64_t(r.xoffset) + r.width <= object.d.width && int64_t(r.yoffset) + r.height <= object.d.height;
    };
    if (!valid(source, copy.sv, copy.has_sv, copy.sr) || !valid(destination, copy.dv, copy.has_dv, copy.dr) ||
        source.serial == destination.serial || source.d.format != destination.d.format ||
        (copy.flags & ~(NVN_COPY_FLAGS_ENGINE_2D_BIT | NVN_COPY_FLAGS_LINEAR_FILTER_BIT)))
    {
        const auto describe = [](const tex_t &object, const view_t &view, bool has_view, const NVNcopyRegion &r) {
            char message[200];
            std::snprintf(message, sizeof(message),
                          "texture #%llu format %d target %d %ux%u mips %u samples %d view %d/%d/%d/%d rect (%d,%d,%d) %dx%dx%d",
                          static_cast<unsigned long long>(object.serial), object.d.format, object.d.target,
                          object.d.width, object.d.height, object.d.levels, object.d.samples, has_view,
                          view.base_level, view.min_layer, view.format, r.xoffset, r.yoffset, r.zoffset,
                          r.width, r.height, r.depth);
            return std::string(message);
        };
        throw std::runtime_error("Unsupported NVN image copy flags " + std::to_string(copy.flags) +
            " from " + describe(source, copy.sv, copy.has_sv, copy.sr) +
            " to " + describe(destination, copy.dv, copy.has_dv, copy.dr));
    }
    if (!copy.sr.width || !copy.sr.height || !copy.dr.width || !copy.dr.height) return;
    if (source.d.format != NVN_FORMAT_R8 && source.d.format != NVN_FORMAT_RGBA8)
        throw std::runtime_error("Unsupported NVN image copy texel format " + std::to_string(source.d.format));

    const auto image = [this](const tex_t &object, bool reading, bool preserve) {
        if (auto target = targets_.find(object.serial); target != targets_.end()) {
            if (!reading) target->second.touched = true;
            return std::pair{target->second.gpu.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET};
        }
        if (!textures_.contains(object.serial))
            add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height);
        auto &texture = textures_.at(object.serial);
        if (preserve && !texture.ready && !texture.uploaded)
            upload_texture(texture, object);
        if (!reading) texture.uploaded = true;
        return std::pair{texture.gpu.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    };
    const bool partial = copy.dr.xoffset || copy.dr.yoffset ||
        static_cast<uint32_t>(copy.dr.width) != destination.d.width ||
        static_cast<uint32_t>(copy.dr.height) != destination.d.height;
    const auto [source_gpu, source_state] = image(source, true, true);
    if (copy.sr.width != copy.dr.width || copy.sr.height != copy.dr.height) {
        auto target = targets_.find(destination.serial);
        if (target == targets_.end())
            throw std::runtime_error("Scaled NVN texture copy needs a D3D12 render target");
        blit_texture(source_gpu, source_state, target->second, copy.sr, copy.dr,
                     (copy.flags & NVN_COPY_FLAGS_LINEAR_FILTER_BIT) != 0);
        return;
    }
    const auto [destination_gpu, destination_state] = image(destination, false, partial);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = source_gpu;
    dst.pResource = destination_gpu;
    const D3D12_BOX box{static_cast<UINT>(copy.sr.xoffset), static_cast<UINT>(copy.sr.yoffset), 0,
                        static_cast<UINT>(copy.sr.xoffset + copy.sr.width),
                        static_cast<UINT>(copy.sr.yoffset + copy.sr.height), 1};
    transition(source_gpu, source_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(destination_gpu, destination_state, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyTextureRegion(&dst, copy.dr.xoffset, copy.dr.yoffset, 0, &src, &box);
    transition(source_gpu, D3D12_RESOURCE_STATE_COPY_SOURCE, source_state);
    transition(destination_gpu, D3D12_RESOURCE_STATE_COPY_DEST, destination_state);
}

void Replay::Device::blit_texture(ID3D12Resource *source, D3D12_RESOURCE_STATES before,
                                 ColorTarget &destination, const NVNcopyRegion &sr,
                                 const NVNcopyRegion &dr, bool linear, bool flip_y)
{
    auto &root = blit_roots_[linear];
    auto &pipeline = blit_pipelines_[linear];
    if (!pipeline) {
        D3D12_DESCRIPTOR_RANGE srv{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER bindings[2]{};
        bindings[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        bindings[0].DescriptorTable = {1, &srv};
        bindings[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        bindings[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        bindings[1].Constants = {0, 0, 4};
        bindings[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = linear ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC layout{2, bindings, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        root = root_signature(device_.Get(), layout);

        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root.Get();
        desc.VS = {texture_blit_vertex_dxil, sizeof(texture_blit_vertex_dxil)};
        desc.PS = {texture_blit_fragment_dxil, sizeof(texture_blit_fragment_dxil)};
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        check(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline)), "Create NVN texture blit pipeline");
    }

    auto &page = reserve_descriptors(1, 0);
    const auto descriptor = page.views_used++ *
        uint64_t(device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
    auto cpu = page.views->GetCPUDescriptorHandleForHeapStart();
    auto gpu = page.views->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += descriptor;
    gpu.ptr += descriptor;
    device_->CreateShaderResourceView(source, nullptr, cpu);
    const auto size = source->GetDesc();
    const float width = static_cast<float>(size.Width), height = static_cast<float>(size.Height);
    const float coordinates[] = {sr.xoffset / width, (sr.yoffset + (flip_y ? sr.height : 0)) / height,
                                  sr.width / width, (flip_y ? -sr.height : sr.height) / height};
    const D3D12_VIEWPORT viewport{float(dr.xoffset), float(dr.yoffset), float(dr.width), float(dr.height), 0, 1};
    const D3D12_RECT rectangle{dr.xoffset, dr.yoffset, dr.xoffset + dr.width, dr.yoffset + dr.height};
    const auto rtv = destination.heap->GetCPUDescriptorHandleForHeapStart();
    if (before != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
        transition(source, before, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list_->SetGraphicsRootSignature(root.Get());
    list_->SetPipelineState(pipeline.Get());
    list_->SetGraphicsRootDescriptorTable(0, gpu);
    list_->SetGraphicsRoot32BitConstants(1, 4, coordinates, 0);
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->RSSetViewports(1, &viewport);
    list_->RSSetScissorRects(1, &rectangle);
    list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    list_->DrawInstanced(3, 1, 0, 0);
    if (before != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
        transition(source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, before);
    destination.touched = true;
}

template<class Command>
Command read_draw(std::span<const std::byte> payload)
{
    if (payload.size() != offsetof(Command, ind) && payload.size() != sizeof(Command))
        throw std::runtime_error("Invalid NVN draw record");
    Command command{};
    std::memcpy(&command, payload.data(), payload.size());
    if (command.prim != NVN_DRAW_PRIMITIVE_TRIANGLES || command.count < 0 ||
        command.instances < 0 || command.base_instance < 0 || command.ind || command.mdi_cnt)
        throw std::runtime_error("Unsupported NVN draw");
    return command;
}

void Replay::Device::draw(std::span<const std::byte> payload, bool indexed, const GraphicsProgram *program,
                          ColorTarget *target, Texture *texture, BlendMode blend, const DrawRegion &region)
{
    if (!program || !target) throw std::runtime_error("NVN draw needs a program and target");
    if (program->textured && (!texture || !(texture->ready || texture->uploaded)))
        throw std::runtime_error("NVN draw needs an uploaded texture");
    if (program->textured) {
        ID3D12DescriptorHeap *heaps[] = {texture->heap.Get()};
        list_->SetDescriptorHeaps(1, heaps);
        bound_views_ = nullptr;
    }
    list_->SetGraphicsRootSignature(graphics_root_.Get());
    if (program->textured)
        list_->SetGraphicsRootDescriptorTable(0, texture->heap->GetGPUDescriptorHandleForHeapStart());
    list_->SetPipelineState(program->pipelines[blend].Get());
    set_draw_region(*target, region);
    emit_draw(payload, indexed, false);
    target->touched = true;
}

void Replay::Device::set_draw_region(ColorTarget &target, const DrawRegion &region)
{
    const auto &image = target.footprint.Footprint;
    D3D12_VIEWPORT viewport{0, 0, static_cast<float>(image.Width), static_cast<float>(image.Height),
                            region.depth.n, region.depth.f};
    if (region.viewport.n == 1) {
        const auto &v = region.viewport.v[0];
        if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) || !std::isfinite(v[3]) ||
            v[2] < 0 || v[3] < 0)
            throw std::runtime_error("Invalid NVN viewport dimensions");
        viewport.TopLeftX = v[0];
        viewport.TopLeftY = v[1];
        viewport.Width = v[2];
        viewport.Height = v[3];
    }
    D3D12_RECT scissor{0, 0, static_cast<LONG>(image.Width), static_cast<LONG>(image.Height)};
    if (region.scissor_set) {
        const auto &s = region.scissor;
        const auto left = int64_t(s.x);
        const auto top = int64_t(s.y);
        scissor.left = static_cast<LONG>(std::clamp<int64_t>(left, 0, image.Width));
        scissor.right = static_cast<LONG>(std::clamp<int64_t>(left + s.w, scissor.left, image.Width));
        scissor.top = static_cast<LONG>(std::clamp<int64_t>(top, 0, image.Height));
        scissor.bottom = static_cast<LONG>(std::clamp<int64_t>(top + s.h, scissor.top, image.Height));
    }
    const auto view = target.heap->GetCPUDescriptorHandleForHeapStart();
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->RSSetViewports(1, &viewport);
    list_->RSSetScissorRects(1, &scissor);
    list_->OMSetRenderTargets(1, &view, FALSE, nullptr);
}

void Replay::Device::emit_draw(std::span<const std::byte> payload, bool indexed, bool guest)
{
    if (indexed) {
        const auto command = read_draw<p_draw_idx>(payload);
        if (command.count == 0) return;
        if (command.itype != NVN_INDEX_TYPE_UNSIGNED_SHORT && command.itype != NVN_INDEX_TYPE_UNSIGNED_INT)
            throw std::runtime_error("Unsupported NVN index format");
        const bool wide = command.itype == NVN_INDEX_TYPE_UNSIGNED_INT;
        const uint64_t stride = wide ? 4 : 2;
        const uint64_t size = command.count * stride;
        if (size > UINT_MAX || command.ibuf % stride)
            throw std::runtime_error("Invalid NVN index range");
        D3D12_GPU_VIRTUAL_ADDRESS index_address;
        if (guest) {
            index_address = upload_bytes(guest_bytes(command.ibuf, size), false);
        } else {
            uint64_t offset;
            auto &indices = resolve(command.ibuf, size, offset);
            if (offset % stride) throw std::runtime_error("Unaligned GPU index range");
            transition(indices, D3D12_RESOURCE_STATE_INDEX_BUFFER);
            index_address = indices.gpu->GetGPUVirtualAddress() + offset;
        }
        const D3D12_INDEX_BUFFER_VIEW index_view{index_address,
            static_cast<UINT>(size), wide ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
        list_->IASetIndexBuffer(&index_view);
        list_->DrawIndexedInstanced(command.count, command.instances ? command.instances : 1, 0,
                                    command.base_vertex, command.base_instance);
    } else {
        const auto command = read_draw<p_draw>(payload);
        if (command.first < 0) throw std::runtime_error("Invalid NVN first vertex");
        list_->DrawInstanced(command.count, command.instances ? command.instances : 1,
                             command.first, command.base_instance);
    }
}

std::span<const std::byte> Replay::Device::guest_bytes(uint64_t address, uint64_t size)
{
    if (!size || size > UINT32_MAX || !guest_access_.readable ||
        !guest_access_.readable(address, size))
        throw std::runtime_error("Unreadable NVN guest buffer");
    return {reinterpret_cast<const std::byte *>(address), static_cast<size_t>(size)};
}

D3D12_GPU_VIRTUAL_ADDRESS Replay::Device::upload_bytes(std::span<const std::byte> data, bool constant)
{
    timing_.upload += data.size();
    const auto size = (data.size() + 255) & ~size_t{255};
    if (!size || (constant && size > 65536)) throw std::runtime_error("Invalid NVN GPU upload size");
    auto page = std::find_if(upload_pages_.begin(), upload_pages_.end(),
        [size](const UploadPage &item) { return size <= item.size - item.used; });
    if (page == upload_pages_.end()) {
        UploadPage item;
        item.size = std::max<size_t>(size, 2 * 1024 * 1024);
        item.resource = buffer(item.size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE no_read{};
        void *mapped;
        check(item.resource->Map(0, &no_read, &mapped), "Map NVN upload page");
        item.memory = static_cast<std::byte *>(mapped);
        upload_pages_.push_back(std::move(item));
        page = std::prev(upload_pages_.end());
    }
    const auto address = page->resource->GetGPUVirtualAddress() + page->used;
    auto *mapped = page->memory + page->used;
    std::memcpy(mapped, data.data(), data.size());
    if (constant) std::memset(mapped + data.size(), 0, size - data.size());
    page->used += size;
    return address;
}

void Replay::Device::draw_guest(std::span<const std::byte> payload, bool indexed,
                               ColorTarget &target, const ReplayState &state)
{
    ++timing_.draws;
    if (!state.graphics || !guest_access_.readable ||
        !guest_access_.readable(reinterpret_cast<uint64_t>(state.graphics), sizeof(prog_t)))
        throw std::runtime_error("NVN draw needs a readable guest program");
    auto program = guest_programs_.find(state.graphics->serial);
    if (program == guest_programs_.end() || program->second.vertex.code.empty() || program->second.fragment.code.empty())
        throw std::runtime_error("NVN draw needs translated vertex and fragment stages");
    auto &geometry = program->second;
    const auto &vertex = geometry.vertex;
    const auto &fragment = geometry.fragment;
    if ((vertex.inputs & ~0xffffu) || state.depth_stencil.st || state.depth_stencil.dt ||
        state.samples.samples > 1 || state.samples.a2c || state.polygon.mode != NVN_POLYGON_MODE_FILL ||
        state.polygon.cull == NVN_FACE_FRONT_AND_BACK || state.polygon.offset_en ||
        state.color.logic_op != NVN_LOGIC_OP_COPY || state.color.alpha_func != NVN_ALPHA_FUNC_ALWAYS ||
        state.blend.target || state.blend.adv)
        throw std::runtime_error("Unsupported NVN guest graphics pipeline state");
    if (state.discard) return;

    std::vector<GuestBinding> bindings;
    for (const auto &[stage, shader] : {std::pair{int(NVN_SHADER_STAGE_VERTEX), &vertex},
                                        std::pair{int(NVN_SHADER_STAGE_FRAGMENT), &fragment}})
        for (const auto &binding : shader->bindings) {
            bindings.push_back({binding, shader, stage});
            if (binding.kind == DMSH_VK_KIND_TEX && binding.skind) {
                auto sampler = binding;
                sampler.kind = binding.skind;
                sampler.reg = binding.sreg;
                bindings.push_back({sampler, shader, stage});
            }
        }
    enum class BindingType { cbv, srv, sampler };
    const auto type = [](const dmsh_vk_bind &binding) {
        switch (binding.kind) {
        case DMSH_VK_KIND_CBUF: case DMSH_VK_KIND_C1: case DMSH_VK_KIND_SUPPORT: return BindingType::cbv;
        case DMSH_VK_KIND_TEX: return BindingType::srv;
        case DMSH_VK_KIND_SAMP_TEX: case DMSH_VK_KIND_SAMP_ID: return BindingType::sampler;
        default: throw std::runtime_error("Unsupported NVN DXIL binding kind " + std::to_string(binding.kind));
        }
    };
    UINT view_count = 0, sampler_count = 0;
    for (const auto &binding : bindings) {
        if (binding.binding.set || binding.binding.count != 1)
            throw std::runtime_error("Unsupported NVN DXIL register array or space");
        switch (type(binding.binding)) {
        case BindingType::srv: ++view_count; break;
        case BindingType::sampler: ++sampler_count; break;
        default: break;
        }
    }
    if (!geometry.root) {
        std::vector<D3D12_DESCRIPTOR_RANGE> ranges(bindings.size());
        std::vector<D3D12_ROOT_PARAMETER> parameters(bindings.size());
        for (size_t i = 0; i < bindings.size(); ++i) {
            const auto &entry = bindings[i];
            const auto resource = type(entry.binding);
            auto &parameter = parameters[i];
            parameter.ShaderVisibility = entry.stage == NVN_SHADER_STAGE_VERTEX ?
                D3D12_SHADER_VISIBILITY_VERTEX : D3D12_SHADER_VISIBILITY_PIXEL;
            if (resource == BindingType::cbv) {
                parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                parameter.Descriptor = {entry.binding.binding, 0};
            } else {
                ranges[i] = {resource == BindingType::srv ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV :
                             D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, entry.binding.binding, 0, 0};
                parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                parameter.DescriptorTable = {1, &ranges[i]};
            }
        }
        D3D12_ROOT_SIGNATURE_DESC root{};
        root.NumParameters = static_cast<UINT>(parameters.size());
        root.pParameters = parameters.data();
        root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        geometry.root = root_signature(device_.Get(), root);
    }

    GuestPipelineKey key{};
    key.attributes = std::to_array(state.attributes.st);
    for (size_t i = 0; i < key.divisors.size(); ++i) key.divisors[i] = state.streams.st[i].divisor;
    std::memcpy(&key.blend, &state.blend, sizeof(state.blend));
    std::memcpy(&key.color, &state.color, sizeof(state.color));
    std::memcpy(&key.polygon, &state.polygon, sizeof(state.polygon));
    key.mask = state.channels.mask & 15;
    key.depth_clamp = state.depth_clamp;
    key.lower_left = state.region.lower_left;
    std::array<D3D12_INPUT_ELEMENT_DESC, 16> input{};
    UINT attribute_count = 0;
    uint32_t streams = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if (!(vertex.inputs & (1u << i))) continue;
        if (i >= static_cast<unsigned>(state.attributes.n))
            throw std::runtime_error("Missing NVN vertex attribute");
        va_st attribute{};
        std::memcpy(&attribute, &key.attributes[i], sizeof(attribute));
        if (attribute.stream >= 16)
            throw std::runtime_error("Invalid NVN vertex attribute stream");
        const auto divisor = key.divisors[attribute.stream];
        streams |= 1u << attribute.stream;
        input[attribute_count++] = {"TEXCOORD", i, vertex_format(attribute.fmt), attribute.stream, attribute.offset,
            divisor ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
            divisor};
    }
    auto pipeline = geometry.pipelines.find(key);
    if (pipeline == geometry.pipelines.end()) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = geometry.root.Get();
        const auto code = key.lower_left ? vertex.lower_left_code : vertex.code;
        if (code.empty()) throw std::runtime_error("Rebuild the DXIL library to include the lower-left vertex shader");
        desc.VS = {code.data(), code.size()};
        desc.PS = {fragment.code.data(), fragment.code.size()};
        desc.InputLayout = {input.data(), attribute_count};
        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = state.polygon.cull == NVN_FACE_FRONT ? D3D12_CULL_MODE_FRONT :
            state.polygon.cull == NVN_FACE_BACK ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
        desc.RasterizerState.FrontCounterClockwise = (state.polygon.front == NVN_FRONT_FACE_CCW) != key.lower_left;
        desc.RasterizerState.DepthClipEnable = !state.depth_clamp;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        auto &blend = desc.BlendState.RenderTarget[0];
        blend.RenderTargetWriteMask = static_cast<UINT8>(key.mask);
        blend.BlendEnable = state.color.blend_en & 1;
        blend.SrcBlend = blend_factor(state.blend.src_rgb, false);
        blend.DestBlend = blend_factor(state.blend.dst_rgb, false);
        blend.BlendOp = blend_operation(state.blend.eq_rgb);
        blend.SrcBlendAlpha = blend_factor(state.blend.src_a, true);
        blend.DestBlendAlpha = blend_factor(state.blend.dst_a, true);
        blend.BlendOpAlpha = blend_operation(state.blend.eq_a);
        ComPtr<ID3D12PipelineState> native;
        check(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&native)), "Create guest NVN DXIL pipeline");
        pipeline = geometry.pipelines.emplace(key, std::move(native)).first;
    }
    list_->SetGraphicsRootSignature(geometry.root.Get());
    list_->SetPipelineState(pipeline->second.Get());
    for (unsigned i = 0; i < 16; ++i) {
        if (!(streams & (1u << i))) continue;
        const auto &range = state.vertex_buffers[i];
        const auto stride = state.streams.st[i].stride;
        if (stride > D3D12_REQ_MULTI_ELEMENT_STRUCTURE_SIZE_IN_BYTES)
            throw std::runtime_error("Invalid NVN vertex stream stride");
        const D3D12_VERTEX_BUFFER_VIEW view{upload_bytes(guest_bytes(range.address, range.size), false),
                                           static_cast<UINT>(range.size), stride};
        list_->IASetVertexBuffers(i, 1, &view);
    }

    auto *descriptors = view_count || sampler_count ? &reserve_descriptors(view_count, sampler_count) : nullptr;
    std::vector<ColorTarget *> sampled_targets;
    for (UINT i = 0; i < bindings.size(); ++i) {
        const auto &entry = bindings[i];
        const auto &binding = entry.binding;
        const auto resource = type(binding);
        if (resource == BindingType::cbv) {
            std::array<float, 348> support{};
            std::span<const std::byte> data;
            if (binding.kind == DMSH_VK_KIND_SUPPORT) {
                support[0] = state.alpha_ref;
                for (size_t scale = 48; scale < support.size(); scale += 4) support[scale] = 1.f;
                data = std::as_bytes(std::span(support));
            } else if (binding.kind == DMSH_VK_KIND_C1) {
                data = entry.shader->constants;
            } else {
                const auto &range = state.uniform_buffers.at(entry.stage).at(binding.reg);
                data = guest_bytes(range.address, range.size);
            }
            list_->SetGraphicsRootConstantBufferView(i, upload_bytes(data, true));
            continue;
        }

        auto &heap = resource == BindingType::srv ? descriptors->views : descriptors->samplers;
        const auto increment = device_->GetDescriptorHandleIncrementSize(heap->GetDesc().Type);
        const auto slot = resource == BindingType::srv ? descriptors->views_used++ : descriptors->samplers_used++;
        auto cpu = heap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = heap->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += uint64_t(slot) * increment;
        gpu.ptr += uint64_t(slot) * increment;
        const auto handle = binding.kind == DMSH_VK_KIND_SAMP_ID ? uint64_t(binding.reg) << 20 :
            state.texture_handles.at(entry.stage).at(binding.reg);
        if (resource == BindingType::srv) {
            tex_t object{};
            view_t view{};
            if (!guest_access_.texture || !guest_access_.texture(
                    binding_address(state.texture_pool, handle & 0xfffff), &object, &view))
                throw std::runtime_error("Unregistered NVN texture in DXIL binding");
            const unsigned base_level = view.set_levels ? view.base_level : 0;
            const unsigned levels = view.set_levels ? view.nlevels : object.d.levels;
            if (object.d.target != NVN_TEXTURE_TARGET_2D || object.d.samples > 1 || !levels ||
                base_level >= object.d.levels || levels > object.d.levels - base_level ||
                (view.set_layers && (view.min_layer || view.nlayers != 1)) ||
                (view.set_target && view.target != NVN_TEXTURE_TARGET_2D) ||
                (view.set_format && view.format != object.d.format)) {
                char text[220];
                std::snprintf(text, sizeof(text),
                    "Unsupported NVN DXIL sampled texture view #%llu, format %d, target %d, %ux%u, mips %u, samples %d, view format %d, base mip %d count %d, layer %d count %d",
                    static_cast<unsigned long long>(object.serial), object.d.format, object.d.target,
                    object.d.width, object.d.height, object.d.levels, object.d.samples, view.set_format ? int(view.format) : -1,
                    view.set_levels ? int(view.base_level) : -1, view.nlevels,
                    view.set_layers ? int(view.min_layer) : -1, view.nlayers);
                throw std::runtime_error(text);
            }
            ID3D12Resource *image;
            if (auto attachment = targets_.find(object.serial); attachment != targets_.end()) {
                auto *source = &attachment->second;
                if (source == &target) throw std::runtime_error("NVN draw samples its own render target");
                if (std::getenv("DM_HORIZON_ORIGIN_TRACE") &&
                    traced_render_targets_.try_emplace(std::pair{object.serial, state.target}, true).second) {
                    std::printf("[nvn] Sample target %llu (%ux%u) into %llu, lower-left %d\n",
                        static_cast<unsigned long long>(object.serial), object.d.width, object.d.height,
                        static_cast<unsigned long long>(state.target), state.region.lower_left);
                    std::fflush(stdout);
                }
                image = source->gpu.Get();
                if (std::find(sampled_targets.begin(), sampled_targets.end(), source) == sampled_targets.end()) {
                    transition(image, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
                    sampled_targets.push_back(source);
                }
            } else {
                if (!textures_.contains(object.serial))
                    add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height,
                                static_cast<uint16_t>(object.d.levels));
                auto &texture = textures_.at(object.serial);
                if (!texture.ready && !texture.uploaded) {
                    upload_texture(texture, object);
                    texture.uploaded = true;
                }
                image = texture.gpu.Get();
                if (entry.stage != NVN_SHADER_STAGE_FRAGMENT)
                    throw std::runtime_error("Unsupported NVN vertex texture sampling");
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
            desc.Format = texture_format(object.d.format);
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            desc.Texture2D.MostDetailedMip = base_level;
            desc.Texture2D.MipLevels = levels;
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (view.set_swizzle || object.set_swz) {
                std::array<UINT, 4> swizzle{};
                for (unsigned c = 0; c < 4; ++c) {
                    const auto channel = view.set_swizzle ? view.swz[c] : (object.swz >> (3 * c)) & 7;
                    if (channel > 5) throw std::runtime_error("Invalid NVN texture swizzle");
                    swizzle[c] = channel < 2 ? channel + 4 : channel - 2;
                }
                desc.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
                    swizzle[0], swizzle[1], swizzle[2], swizzle[3]);
            }
            device_->CreateShaderResourceView(image, &desc, cpu);
        } else {
            samp_par state_sampler{};
            if (!guest_access_.sampler || !guest_access_.sampler(
                    binding_address(state.sampler_pool, static_cast<unsigned>(handle >> 20)), &state_sampler))
                throw std::runtime_error("Unregistered NVN sampler in DXIL binding");
            if (state_sampler.cmp_mode || state_sampler.reduction || state_sampler.aniso > 1.f)
                throw std::runtime_error("Unsupported NVN sampler comparison, reduction or anisotropy");
            const auto min = state_sampler.minf & 1 ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            const auto mag = state_sampler.magf ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            const auto mip = state_sampler.minf >= 4 ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            D3D12_SAMPLER_DESC sampler{};
            sampler.Filter = D3D12_ENCODE_BASIC_FILTER(min, mag, mip, D3D12_FILTER_REDUCTION_TYPE_STANDARD);
            sampler.AddressU = address_mode(state_sampler.ws);
            sampler.AddressV = address_mode(state_sampler.wt);
            sampler.AddressW = address_mode(state_sampler.wr);
            sampler.MipLODBias = state_sampler.lod_bias;
            sampler.MinLOD = state_sampler.lod_min;
            sampler.MaxLOD = state_sampler.minf < 2 ? 0.f : state_sampler.lod_max;
            sampler.MaxAnisotropy = 1;
            sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            std::copy_n(state_sampler.border, 4, sampler.BorderColor);
            device_->CreateSampler(&sampler, cpu);
        }
        list_->SetGraphicsRootDescriptorTable(i, gpu);
    }
    set_draw_region(target, state.region);
    emit_draw(payload, indexed, true);
    for (auto *source : sampled_targets)
        transition(source->gpu.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    target.touched = true;
}

void Replay::Device::copy_color_to_readback(ColorTarget &target)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {target.gpu.Get(), 0, D3D12_RESOURCE_STATE_RENDER_TARGET,
                          D3D12_RESOURCE_STATE_COPY_SOURCE};
    list_->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = target.gpu.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = target.readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = target.footprint;
    list_->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    list_->ResourceBarrier(1, &barrier);
}

void Replay::Device::replay(std::span<const std::byte> records, ReplayState &state)
{
    while (records.size() >= sizeof(op_hdr)) {
        auto header = read_payload<op_hdr>(records.first(sizeof(op_hdr)));
        if (header.size < sizeof(op_hdr) || header.size > records.size() || header.size % 8)
            throw std::runtime_error("Invalid NVN record header");
        auto payload = records.subspan(sizeof(op_hdr), header.size - sizeof(op_hdr));
        records = records.subspan(header.size);
        switch (header.op) {
        case OP_COPY_B2B: copy(read_payload<p_copy_b2b>(payload)); break;
        case OP_COPY_B2T: copy_texture(payload); break;
        case OP_COPY_T2T: copy_textures(payload); break;
        case OP_CLEAR_TEX: clear_texture(payload); break;
        case OP_CLEAR_BUF: fill(read_payload<p_clear_buf>(payload)); break;
        case OP_UPDATE_UB: {
            constexpr size_t reserved = 2 * sizeof(uint64_t);
            if (payload.size() < reserved) throw std::runtime_error("Invalid NVN uniform update header");
            const auto range = read_payload<std::array<uint64_t, 2>>(payload.first(reserved));
            const auto [address, bytes] = range;
            if (bytes > payload.size() - reserved)
                throw std::runtime_error("Truncated NVN uniform update");
            if (bytes) {
                if (!guest_access_.writable || !guest_access_.writable(address, bytes))
                    throw std::runtime_error("Unwritable NVN uniform update destination");
                // Draws snapshot the current uniform bytes into their own D3D12
                // upload ranges, so earlier commands retain their old values.
                std::memmove(reinterpret_cast<void *>(address), payload.data() + reserved, bytes);
            }
            break;
        }
        case OP_BARRIER: {
            const auto bits = read_payload<uint64_t>(payload);
            if (bits & ~uint64_t{0xff}) throw std::runtime_error("Unsupported NVN barrier bits");
            if (bits) {
                // The supported draws use explicit transitions for data that
                // changes resource usage. A global UAV barrier orders writes
                // that stay in UAV state, such as dependent compute dispatches.
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                list_->ResourceBarrier(1, &barrier);
            }
            break;
        }
        case OP_BIND_PROGRAM: {
            const auto binding = read_payload<p_bind_program>(payload);
            if (binding.stages == NVN_SHADER_STAGE_COMPUTE_BIT)
                state.compute = binding.prog;
            else if (binding.stages == (NVN_SHADER_STAGE_VERTEX_BIT | NVN_SHADER_STAGE_FRAGMENT_BIT))
                state.graphics = binding.prog;
            else
                throw std::runtime_error("Unsupported NVN program stage mask");
            break;
        }
        case OP_BIND_VBUF1: {
            const auto binding = read_payload<p_bind_vbuf1>(payload);
            state.vertex_buffers.at(binding.index) = {binding.addr, binding.size};
            break;
        }
        case OP_BIND_VATTR:
            state.attributes = read_payload<p_bind_vattr>(payload);
            break;
        case OP_BIND_VSTREAM:
            state.streams = read_payload<p_bind_vstream>(payload);
            break;
        case OP_BIND_UBO: {
            const auto binding = read_payload<p_bind_buf>(payload);
            state.uniform_buffers.at(binding.stage).at(binding.index) = {binding.addr, binding.size};
            break;
        }
        case OP_SET_TEX_POOL:
        case OP_SET_SAMP_POOL: {
            const auto binding = read_payload<p_set_pool>(payload);
            auto &pool = header.op == OP_SET_TEX_POOL ? state.texture_pool : state.sampler_pool;
            pool = binding.pool ? *binding.pool : dpool_t{};
            break;
        }
        case OP_BIND_SSBO:
            state.storage = read_payload<p_bind_buf>(payload);
            if (state.storage.stage != NVN_SHADER_STAGE_COMPUTE || state.storage.index != 0)
                throw std::runtime_error("Unsupported NVN storage buffer binding");
            break;
        case OP_DISPATCH: {
            const auto program = compute_programs_.find(state.compute);
            if (program == compute_programs_.end())
                throw std::runtime_error("Unregistered NVN compute program");
            dispatch(read_payload<p_dispatch>(payload), program->second.Get(), state.storage);
            break;
        }
        case OP_PRIM_RESTART: state.restart = read_payload<p_prim_restart>(payload); break;
        case OP_POLY_OFFSET: state.offset = read_payload<p_poly_offset>(payload); break;
        case OP_ALPHA_REF: state.alpha_ref = read_payload<p_alpha_ref>(payload).ref; break;
        case OP_BLEND_COLOR: state.blend_color = read_payload<p_blend_color>(payload); break;
        case OP_DEPTH_CLAMP: state.depth_clamp = read_payload<p_depth_clamp>(payload).on != 0; break;
        case OP_RAST_DISCARD: state.discard = read_payload<p_rast_discard>(payload).on != 0; break;
        case OP_STENCIL: {
            const auto stencil = read_payload<p_stencil>(payload.first(sizeof(p_stencil)));
            const int values[] = {stencil.value_mask, stencil.mask, stencil.ref};
            if (stencil.which < 0 || stencil.which > 2)
                throw std::runtime_error("Invalid NVN stencil field");
            if (stencil.face & NVN_FACE_FRONT) state.stencil[0][stencil.which] = values[stencil.which];
            if (stencil.face & NVN_FACE_BACK) state.stencil[1][stencil.which] = values[stencil.which];
            break;
        }
        case OP_RENDER_COND: {
            const auto predication = read_payload<p_render_cond>(payload);
            if (predication.mode != 2 && predication.mode != 3)
                throw std::runtime_error("Unsupported NVN conditional rendering");
            state.draw_enabled = predication.mode == 2;
            break;
        }
        case OP_BIND_TEX1: {
            constexpr size_t compact = offsetof(p_bind_tex1, tbase);
            p_bind_tex1 binding{};
            if (payload.size() != compact && payload.size() != sizeof(binding))
                throw std::runtime_error("Invalid NVN texture binding record");
            std::memcpy(&binding, payload.data(), payload.size());
            const bool no_base = (binding.stage & BIND_TEX1_NOBASE) != 0;
            if (no_base != (payload.size() == compact) ||
                binding.tbase < 0 || binding.sbase < 0)
                throw std::runtime_error("Unsupported NVN texture binding");
            p_bind_handles normalized{};
            bind_rec(OP_BIND_TEX1, &binding, &normalized);
            state.texture_handles.at(normalized.stage).at(normalized.first) = normalized.h[0];
            break;
        }
        case OP_BIND_STATE: {
            if (payload.size() < sizeof(int32_t))
                throw std::runtime_error("Invalid NVN state record");
            const auto kind = read_payload<int32_t>(payload.first(sizeof(int32_t)));
            auto data = payload.subspan(sizeof(kind));
            switch (kind) {
            case 0: state.blend = read_payload<blend_st>(data.first(sizeof(blend_st))); break;
            case 1: state.color = read_payload<color_st>(data); break;
            case 2: state.channels = read_payload<chmask_st>(data); break;
            case 3: state.samples = read_payload<ms_st>(data.first(sizeof(ms_st))); break;
            case 4: state.polygon = read_payload<poly_st>(data); break;
            case 5: state.depth_stencil = read_payload<ds_st>(data.first(sizeof(ds_st))); break;
            default: throw std::runtime_error("Unsupported NVN state binding");
            }
            break;
        }
        case OP_SET_RT: state.target = select_target(payload); break;
        case OP_VIEWPORTS: {
            const auto viewports = read_payload<p_viewports>(payload);
            if (viewports.first < 0 || viewports.first > 16 || viewports.n < 0 ||
                viewports.n > 16 - viewports.first)
                throw std::runtime_error("Invalid NVN viewport range");
            if (viewports.first == 0 && viewports.n) {
                state.region.viewport = viewports;
                state.region.viewport.n = 1;
            }
            break;
        }
        case OP_SCISSOR:
            state.region.scissor = read_payload<p_scissor>(payload);
            state.region.scissor_set = true;
            break;
        case OP_DEPTH_RANGE: {
            const auto depth = read_payload<p_depth_range>(payload);
            if (!(depth.n >= 0 && depth.f <= 1 && depth.n <= depth.f))
                throw std::runtime_error("Unsupported NVN depth range");
            state.region.depth = depth;
            break;
        }
        case OP_CLEAR_COLOR: {
            const auto clear = read_payload<p_clear_color>(payload);
            auto target = targets_.find(state.target);
            if (target == targets_.end() || clear.index != 0 || clear.mask != D3D12_COLOR_WRITE_ENABLE_ALL)
                throw std::runtime_error("Unsupported NVN color clear");
            list_->ClearRenderTargetView(target->second.heap->GetCPUDescriptorHandleForHeapStart(),
                                         clear.rgba, 0, nullptr);
            target->second.touched = true;
            break;
        }
        case OP_DRAW:
        case OP_DRAW_IDX:
            if (state.draw_enabled) {
                if (header.op == OP_DRAW_IDX && state.restart.on)
                    throw std::runtime_error("Unsupported NVN primitive restart on indexed draw");
                const auto program = graphics_programs_.find(state.graphics);
                const auto target = targets_.find(state.target);
                if (target == targets_.end())
                    throw std::runtime_error("NVN draw needs a registered D3D12 target");
                if (program == graphics_programs_.end()) {
                    draw_guest(payload, header.op == OP_DRAW_IDX, target->second, state);
                    break;
                }
                const auto handle = state.texture_handles[NVN_SHADER_STAGE_FRAGMENT][0];
                auto *texture = handle && program->second.textured ?
                    &textures_.at(texture_handles_.at(handle)) : nullptr;
                draw(payload, header.op == OP_DRAW_IDX, &program->second, &target->second, texture,
                     blend_mode(state.color, state.blend), state.region);
            }
            break;
        case OP_END:
            if (!payload.empty() || !records.empty())
                throw std::runtime_error("Invalid NVN END record");
            return;
        default:
            throw std::runtime_error("Unsupported NVN opcode " + std::to_string(header.op));
        }
    }
    throw std::runtime_error("Missing NVN END record");
}

void Replay::Device::begin()
{
    if (!usable_) throw std::runtime_error("D3D12 queue is unavailable");
    check(allocator_->Reset(), "Reset command allocator");
    check(list_->Reset(allocator_.Get(), nullptr), "Reset command list");
    descriptor_page_ = 0;
    bound_views_ = nullptr;
    for (auto &page : descriptor_pages_) page.views_used = page.samplers_used = 0;
}

DescriptorPage &Replay::Device::reserve_descriptors(UINT views, UINT samplers)
{
    while (descriptor_page_ < descriptor_pages_.size()) {
        const auto &page = descriptor_pages_[descriptor_page_];
        if (views <= page.view_count - page.views_used && samplers <= page.sampler_count - page.samplers_used)
            break;
        ++descriptor_page_;
    }
    if (descriptor_page_ == descriptor_pages_.size()) {
        DescriptorPage page{};
        page.view_count = std::max(views, 256u);
        page.sampler_count = std::max(samplers, 256u);
        const D3D12_DESCRIPTOR_HEAP_DESC view_desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, page.view_count,
                                                  D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC sampler_desc{D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, page.sampler_count,
                                                     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        check(device_->CreateDescriptorHeap(&view_desc, IID_PPV_ARGS(&page.views)), "Create NVN SRV page");
        check(device_->CreateDescriptorHeap(&sampler_desc, IID_PPV_ARGS(&page.samplers)), "Create NVN sampler page");
        timing_.heaps += 2;
        descriptor_pages_.push_back(std::move(page));
    }
    auto &page = descriptor_pages_[descriptor_page_];
    if (page.views.Get() != bound_views_) {
        ID3D12DescriptorHeap *heaps[]{page.views.Get(), page.samplers.Get()};
        list_->SetDescriptorHeaps(2, heaps);
        bound_views_ = page.views.Get();
    }
    return page;
}

void Replay::Device::execute()
{
    usable_ = false;
    check(list_->Close(), "Close command list");
    ID3D12CommandList *lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    check(queue_->Signal(fence_.Get(), ++fence_value_), "Signal command fence");
    check(fence_->SetEventOnCompletion(fence_value_, nullptr), "Wait for command fence");
    check(device_->GetDeviceRemovedReason(), "Complete NVN submission");
    usable_ = true;
}

void Replay::Device::submit(std::span<const std::span<const std::byte>> records, bool lower_left,
                            uintptr_t queue, size_t &list_index)
{
    if (records.empty()) return;
    const auto started = timing_.now();
    ++timing_.submits;
    ReplayState state = queue ? queues_[queue] : ReplayState{};
    state.region.lower_left = lower_left;
    begin();
    try {
        for (auto &page : upload_pages_) page.used = 0;
        for (auto &target : targets_) target.second.touched = false;
        for (auto &texture : textures_) texture.second.uploaded = false;
        for (auto &buffer : buffers_) {
            buffer.state = D3D12_RESOURCE_STATE_COMMON;
            void *mapped;
            D3D12_RANGE no_read{};
            check(buffer.upload->Map(0, &no_read, &mapped), "Map upload buffer");
            std::memcpy(mapped, buffer.guest.data(), buffer.guest.size());
            buffer.upload->Unmap(0, nullptr);
            transition(buffer, D3D12_RESOURCE_STATE_COPY_DEST);
            list_->CopyBufferRegion(buffer.gpu.Get(), 0, buffer.upload.Get(), 0, buffer.guest.size());
        }
        for (list_index = 0; list_index < records.size(); ++list_index)
            replay(records[list_index], state);
        for (auto &target : targets_)
            if (target.second.touched && target.second.readback) copy_color_to_readback(target.second);
        for (auto &buffer : buffers_) {
            transition(buffer, D3D12_RESOURCE_STATE_COPY_SOURCE);
            list_->CopyBufferRegion(buffer.readback.Get(), 0, buffer.gpu.Get(), 0, buffer.guest.size());
            transition(buffer, D3D12_RESOURCE_STATE_COMMON);
        }
    } catch (...) {
        usable_ = SUCCEEDED(list_->Close());
        temporary_.clear();
        descriptors_.clear();
        throw;
    }
    const auto encoded = timing_.now();
    execute();
    timing_.encode += encoded - started;
    timing_.submit_wait += timing_.now() - encoded;
    if (queue) queues_[queue] = state;
    temporary_.clear();
    descriptors_.clear();
    for (auto &texture : textures_) texture.second.ready |= texture.second.uploaded;
    for (auto &target : targets_) target.second.ready |= target.second.touched;
    for (auto &buffer : buffers_) {
        void *mapped;
        D3D12_RANGE read{0, buffer.guest.size()};
        check(buffer.readback->Map(0, &read, &mapped), "Map readback buffer");
        std::memcpy(buffer.guest.data(), mapped, buffer.guest.size());
        D3D12_RANGE no_write{};
        buffer.readback->Unmap(0, &no_write);
    }
    for (auto &entry : targets_) {
        auto &target = entry.second;
        if (!target.touched || !target.readback) continue;
        const auto &layout = target.footprint.Footprint;
        void *mapped;
        D3D12_RANGE read{0, layout.RowPitch * (layout.Height - 1) + layout.Width * 4};
        check(target.readback->Map(0, &read, &mapped), "Map render target readback");
        const auto *src = static_cast<const std::byte *>(mapped) + target.footprint.Offset;
        const size_t row_bytes = layout.Width * 4;
        for (size_t row = 0; row < layout.Height; ++row)
            std::memcpy(target.rgba.data() + row * row_bytes, src + row * layout.RowPitch, row_bytes);
        D3D12_RANGE no_write{};
        target.readback->Unmap(0, &no_write);
    }
}

void Replay::Device::attach_window(HWND hwnd, uint32_t width, uint32_t height)
{
    if (swap_ || !hwnd || !width || !height) throw std::invalid_argument("Invalid D3D12 window");
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap;
    check(factory_->CreateSwapChainForHwnd(queue_.Get(), hwnd, &desc, nullptr, nullptr, &swap),
          "Create DXGI swap chain");
    check(factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER), "Configure DXGI window");
    check(swap.As(&swap_), "Get DXGI swap chain interface");
    const D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    for (UINT i = 0; i < backbuffer_rtvs_.size(); ++i) {
        ComPtr<ID3D12Resource> image;
        backbuffer_rtvs_[i].Reset();
        check(swap_->GetBuffer(i, IID_PPV_ARGS(&image)), "Get DXGI render target");
        check(device_->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&backbuffer_rtvs_[i])), "Create DXGI RTV heap");
        device_->CreateRenderTargetView(image.Get(), nullptr, backbuffer_rtvs_[i]->GetCPUDescriptorHandleForHeapStart());
    }
}

void Replay::Device::present(uint64_t serial, unsigned interval, bool lower_left)
{
    const auto started = timing_.now();
    if (!swap_) throw std::runtime_error("No D3D12 presentation window");
    auto &target = targets_.at(serial);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    check(swap_->GetDesc1(&desc), "Get DXGI swap chain size");
    if (!target.ready || desc.Width != target.footprint.Footprint.Width ||
        desc.Height != target.footprint.Footprint.Height)
        throw std::runtime_error("Incompatible NVN presentation target");
    ComPtr<ID3D12Resource> back;
    const auto index = swap_->GetCurrentBackBufferIndex();
    check(swap_->GetBuffer(index, IID_PPV_ARGS(&back)),
          "Get DXGI back buffer");
    begin();
    if (lower_left) {
        const NVNcopyRegion region{0, 0, 0, static_cast<int>(desc.Width), static_cast<int>(desc.Height), 1};
        ColorTarget screen{};
        screen.gpu = back;
        screen.heap = backbuffer_rtvs_[index];
        transition(back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        blit_texture(target.gpu.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, screen, region, region, false, true);
        transition(back.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    } else {
        transition(target.gpu.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyResource(back.Get(), target.gpu.Get());
        transition(back.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
        transition(target.gpu.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    execute();
    descriptors_.clear();
    const auto present_start = timing_.now();
    check(swap_->Present(interval, 0), "Present NVN target");
    timing_.present_wait += present_start - started;
    timing_.dxgi += timing_.now() - present_start;
    timing_.frame();
}

std::vector<std::byte> Replay::Device::read_color_target(uint64_t serial)
{
    auto &target = targets_.at(serial);
    const auto &image = target.footprint.Footprint;
    if (!target.ready) throw std::runtime_error("Cannot read an uninitialized NVN color target");
    const auto bytes_per_row = uint64_t(image.Width) * 4;
    std::vector<std::byte> pixels(bytes_per_row * image.Height);
    auto &readback = target.readback;
    if (!readback)
        readback = buffer(target.footprint.Offset + uint64_t(image.RowPitch) * image.Height,
                          D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    begin();
    copy_color_to_readback(target);
    execute();
    void *memory;
    check(readback->Map(0, nullptr, &memory), "Map NVN frame readback");
    auto *rows = static_cast<const std::byte *>(memory) + target.footprint.Offset;
    for (size_t y = 0; y < image.Height; ++y)
        std::memcpy(pixels.data() + y * bytes_per_row, rows + y * image.RowPitch, bytes_per_row);
    const D3D12_RANGE no_write{};
    readback->Unmap(0, &no_write);
    if (target.rgba.empty()) readback.Reset();
    return pixels;
}

Replay::Replay() : device_(std::make_unique<Device>()) {}
Replay::~Replay() = default;

void Replay::remove_color_target(uint64_t serial) { device_->remove_color_target(serial); }
bool Replay::has_color_target(uint64_t serial) const { return device_->has_color_target(serial); }
void Replay::add_buffer(std::span<std::byte> memory) { device_->add_buffer(memory); }
void Replay::add_compute_program(const void *program, std::span<const std::byte> dxil)
{
    device_->add_compute_program(program, dxil);
}
void Replay::add_color_target(uint64_t serial, uint32_t width, uint32_t height,
                              std::span<std::byte> rgba)
{
    device_->add_color_target(serial, width, height, rgba);
}
void Replay::add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width, uint32_t height)
{
    device_->add_texture(serial, handle, format, width, height);
}
void Replay::add_graphics_program(const void *program, std::span<const std::byte> vertex,
                                  std::span<const std::byte> fragment, bool textured)
{
    device_->add_graphics_program(program, vertex, fragment, textured);
}
void Replay::submit(std::span<const std::byte> records, bool lower_left, uintptr_t queue)
{
    size_t list_index = 0;
    device_->submit(std::span(&records, 1), lower_left, queue, list_index);
}

void Replay::submit_batch(std::span<const std::span<const std::byte>> records, bool lower_left,
                          uintptr_t queue, size_t &list_index)
{
    device_->submit(records, lower_left, queue, list_index);
}

void Replay::forget_queue(uintptr_t queue) { device_->forget_queue(queue); }

void Replay::set_guest_access(GuestAccess access) { device_->set_guest_access(access); }

void Replay::add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment)
{
    device_->add_guest_graphics(serial, vertex, fragment);
}

void Replay::remove_guest_graphics(uint64_t serial) { device_->remove_guest_graphics(serial); }
void Replay::attach_window(void *hwnd, uint32_t width, uint32_t height)
{
    device_->attach_window(static_cast<HWND>(hwnd), width, height);
}
void Replay::detach_window() { device_->detach_window(); }
void Replay::present(uint64_t color_serial, unsigned interval, bool lower_left)
{
    device_->present(color_serial, interval, lower_left);
}

std::vector<std::byte> Replay::read_color_target(uint64_t serial) { return device_->read_color_target(serial); }

} // namespace nvn_d3d12
