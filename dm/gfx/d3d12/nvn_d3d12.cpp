#include "nvn_d3d12.h"
#include "lsfg.h"
#include "compact_positions.h"
#include "packed_vertices.h"
#include "projected_positions.h"
#include "upload_cache.h"
#include "recording_list.h"
extern "C" {
#include "nvn_deswizzle.h"
}
#include "nvn_obj.h"
#include "dmsh_abi.h"
#include "nvn_timestamp.h"
#include "hexagon/session.h"
#include "sgsr1_dxil.h"
#include "hexagon_pack_dxil.h"
#include "hexagon_compose_dxil.h"
#include "fsr1_easu_dxil.h"
#include "fsr1_full_dxil.h"
#include "fsr1_rcas_dxil.h"
#ifdef NVN_D3D12_FSR3
#include "fsr3_temporal.h"
#include "scene_camera.h"
#endif
#include "texture_blit_vertex_dxil.h"
#include "texture_blit_fragment_dxil.h"
#include "texture_blit_depth_dxil.h"
#include "texture_blit_depth_stencil_dxil.h"
#ifdef NVN_D3D12_ASTC
#include "astcenc.h"
#endif

#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <bitset>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nvn_d3d12 {
namespace {

using Microsoft::WRL::ComPtr;

enum class SpatialPass { none, easu, rcas, pack_luma, compose, sgsr };

using PipelineNotice = decltype(GuestAccess::pipeline_creation);

template<class Create>
HRESULT create_notified_pipeline(PipelineNotice notice, Create create)
{
    struct Activity {
        PipelineNotice notify;
        ~Activity() { if (notify) notify(false); }
    } activity{notice};
    if (notice) notice(true);
    return create();
}

struct DrawBreadcrumb {
    std::string_view vertex, fragment;
    int primitive, count, index_type;
};

void check(HRESULT result, const char *operation)
{
    if (SUCCEEDED(result)) return;
    char message[120];
    std::snprintf(message, sizeof(message), "%s failed (0x%08x)", operation,
                  static_cast<unsigned>(result));
    throw std::runtime_error(message);
}

void print_pipeline_messages(ID3D12Device *device)
{
    ComPtr<ID3D12InfoQueue> messages;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&messages)))) {
        const UINT64 count = messages->GetNumStoredMessages();
        std::vector<std::byte> buffer;
        for (UINT64 index = count > 16 ? count - 16 : 0; index < count; ++index) {
            SIZE_T size = 0;
            if (FAILED(messages->GetMessage(index, nullptr, &size))) continue;
            buffer.resize(size);
            auto *message = reinterpret_cast<D3D12_MESSAGE *>(buffer.data());
            if (SUCCEEDED(messages->GetMessage(index, message, &size)))
                std::fprintf(stderr, "[nvn] D3D12: %s\n", message->pDescription);
        }
    }
}

void print_device_removal(ID3D12Device *device, ID3D12GraphicsCommandList *list,
                          std::span<const DrawBreadcrumb> draws)
{
    const auto reason = device->GetDeviceRemovedReason();
    if (SUCCEEDED(reason)) return;
    std::fprintf(stderr, "[nvn] D3D12 device removal reason 0x%08x\n", unsigned(reason));
    print_pipeline_messages(device);
    ComPtr<ID3D12DeviceRemovedExtendedData> diagnostics;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&diagnostics)))) return;
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
    if (SUCCEEDED(diagnostics->GetAutoBreadcrumbsOutput(&breadcrumbs))) {
        for (auto *node = breadcrumbs.pHeadAutoBreadcrumbNode; node; node = node->pNext) {
            if (!node->pLastBreadcrumbValue) continue;
            const auto done = *node->pLastBreadcrumbValue;
            if (done >= node->BreadcrumbCount) continue;
            std::fprintf(stderr, "[nvn] DRED command list completed %u of %u operations, next operation %u\n",
                         done, node->BreadcrumbCount, unsigned(node->pCommandHistory[done]));
            if (node->pCommandList && node->pCommandList != list) continue;
            const auto is_draw = [](auto operation) {
                return operation == D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED ||
                       operation == D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED;
            };
            const auto draw_index = static_cast<size_t>(std::count_if(node->pCommandHistory,
                node->pCommandHistory + done, is_draw));
            if (is_draw(node->pCommandHistory[done]) && draw_index < draws.size()) {
                const auto &draw = draws[draw_index];
                std::fprintf(stderr, "[nvn] DRED draw %zu vertex %.*s pixel %.*s primitive %d count %d index type %d\n",
                             draw_index, int(draw.vertex.size()), draw.vertex.empty() ? "" : draw.vertex.data(),
                             int(draw.fragment.size()), draw.fragment.empty() ? "" : draw.fragment.data(),
                             draw.primitive, draw.count, draw.index_type);
            }
        }
    }
    D3D12_DRED_PAGE_FAULT_OUTPUT fault{};
    if (SUCCEEDED(diagnostics->GetPageFaultAllocationOutput(&fault)) && fault.PageFaultVA)
        std::fprintf(stderr, "[nvn] DRED GPU page fault at %#llx\n",
                     static_cast<unsigned long long>(fault.PageFaultVA));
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

template<class Payload>
Payload read_prefix(std::span<const std::byte> bytes)
{
    if (bytes.size() < sizeof(Payload)) throw std::runtime_error("Truncated NVN state record");
    return read_payload<Payload>(bytes.first(sizeof(Payload)));
}

template<class State>
State read_vertex_state(std::span<const std::byte> payload)
{
    constexpr size_t header = offsetof(State, st);
    if (payload.size() < header) throw std::runtime_error("Truncated NVN vertex state");
    State state{};
    std::memcpy(&state, payload.data(), header);
    if (state.first || state.n < 0 || static_cast<size_t>(state.n) > std::size(state.st))
        throw std::runtime_error("Invalid NVN vertex state range");
    const auto bytes = state.n * sizeof(state.st[0]);
    if (payload.size() != sizeof(State) && payload.size() != ((header + bytes + 7) & ~size_t{7}))
        throw std::runtime_error("Invalid NVN vertex state size");
    std::memcpy(state.st, payload.data() + header, bytes);
    return state;
}

// Track UAV dependencies separately from guest readback. A producer can
// require readback long after its first consumer has ordered the write.
struct StorageOrder {
    bool read_only = false;
    bool deferred = false;

    constexpr bool bind(bool first, bool already_uav, bool write)
    {
        if (first) {
            deferred = already_uav && read_only && !write;
            read_only = !write;
            return already_uav && !deferred;
        }
        // A later binding of the same resource can alias the first in
        // either stage. Order a deferred read before allowing that write.
        if (!write) return false;
        read_only = false;
        return std::exchange(deferred, false);
    }
};

static_assert([] {
    StorageOrder order;
    if (order.bind(true, false, true)) return false; // transition
    if (!order.bind(true, true, false)) return false; // producer to reader
    if (order.bind(true, true, false) || order.bind(false, true, false)) return false;
    if (!order.bind(false, true, true) || order.bind(false, true, true)) return false;
    if (!order.bind(true, true, true) || !order.bind(true, true, false)) return false;
    if (!order.bind(true, true, true) || order.bind(false, true, false)) return false;
    return order.bind(true, true, false) && !order.bind(true, false, false);
}());

struct Buffer {
    std::span<std::byte> guest;
    ComPtr<ID3D12Resource> gpu, upload, readback;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    bool shader_modified = false;
    StorageOrder order{};
    void *storage_readback = nullptr;
    std::byte *mapped_upload = nullptr;
    uint64_t prefix = 0;
    uint64_t storage_ticket = 0;
    uint64_t storage_bytes() const { return prefix + guest.size(); }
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
    UINT view_step = 0, sampler_step = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE view_cpu{}, sampler_cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE view_gpu{}, sampler_gpu{};
};

struct CpuDescriptorPages {
    static constexpr UINT page_size = 256;
    std::vector<ComPtr<ID3D12DescriptorHeap>> pages;
    UINT used = 0, step = 0;

    D3D12_CPU_DESCRIPTOR_HANDLE allocate(ID3D12Device *device, D3D12_DESCRIPTOR_HEAP_TYPE type)
    {
        const auto page = used / page_size, slot = used % page_size;
        if (page == pages.size()) {
            const D3D12_DESCRIPTOR_HEAP_DESC desc{type, page_size, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
            ComPtr<ID3D12DescriptorHeap> heap;
            check(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)), "Create NVN CPU descriptor page");
            pages.push_back(std::move(heap));
            step = device->GetDescriptorHandleIncrementSize(type);
        }
        ++used;
        auto handle = pages[page]->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += uint64_t(slot) * step;
        return handle;
    }
};

struct TimestampPage {
    ComPtr<ID3D12QueryHeap> queries;
    ComPtr<ID3D12Resource> readback;
    void *mapped = nullptr;
    std::array<uint64_t, 64> addresses{};
    struct Samples { size_t first = 0, end = 0; uint64_t initial = 0; };
    std::array<Samples, 64> samples{};
    UINT used = 0;
    UINT resolved = 0;
};

// Default-aligned, single-sample attachment storage. The device indexes
// pages weakly so the last allocation releases the underlying heap.
struct TargetPage {
    static constexpr UINT64 unit = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    static constexpr size_t units = 320;
    using Mask = std::bitset<units>;
    ComPtr<ID3D12Heap> heap;
    Mask used;
};

static std::shared_ptr<TargetPage> find_texture_page(std::vector<std::weak_ptr<TargetPage>> &pages,
                                                     size_t units, const TargetPage::Mask &mask,
                                                     size_t &offset)
{
    const size_t count = mask.count();
    std::erase_if(pages, [](const auto &entry) { return entry.expired(); });
    for (const auto &entry : pages) {
        auto page = entry.lock();
        if (!page || page->used.count() + count > units) continue;
        for (offset = 0; offset + count <= units; ++offset)
            if ((page->used & (mask << offset)).none()) return page;
    }
    offset = 0;
    return {};
}

struct TargetRange {
    std::shared_ptr<TargetPage> page;
    TargetPage::Mask mask;
    TargetRange(std::shared_ptr<TargetPage> owner, TargetPage::Mask bits)
        : page(std::move(owner)), mask(bits) { page->used |= mask; }
    TargetRange(const TargetRange &) = delete;
    TargetRange &operator=(const TargetRange &) = delete;
    ~TargetRange() { page->used &= ~mask; }
};

struct ColorTarget {
    std::shared_ptr<TargetRange> placement;
    std::span<std::byte> rgba;
    ComPtr<ID3D12Resource> gpu, readback;
    ComPtr<ID3D12DescriptorHeap> heap;
    UINT descriptor_stride = 0, slices = 1, mips = 1;
    DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 recycle_bytes = 0;
    uint64_t retired_at = 0;
    bool volume = false;
    bool block_target = false, blocks_dirty = false;
    bool clear_on_submit = false, activation_pending = false;
    bool touched = false;
    bool ready = false;
    bool state_pending = false;

    // One draw can write multiple faces through independent RTVs.
    // Bound tracking to one full set of simultaneous render targets.
    std::array<UINT, D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT> feedback_dirty{};
    unsigned dirty_count = UINT_MAX;

    uint64_t feedback_group = 0;

    void mark_written(UINT subresource = UINT_MAX, bool raster_draw = false)
    {
        // Occlusion cannot account for clears, copies or storage writes.
        if (!raster_draw) feedback_group = 0;
        if (block_target) blocks_dirty = true;
        touched = true;
        if (dirty_count == UINT_MAX) return;
        for (unsigned i = 0; i < dirty_count; ++i)
            if (feedback_dirty[i] == subresource) return;
        if (subresource == UINT_MAX || dirty_count == feedback_dirty.size())
            dirty_count = UINT_MAX;
        else
            feedback_dirty[dirty_count++] = subresource;
    }

    UINT width(unsigned level) const { return std::max(1u, footprint.Footprint.Width >> level); }
    UINT height(unsigned level) const { return std::max(1u, footprint.Footprint.Height >> level); }

    D3D12_CPU_DESCRIPTOR_HANDLE descriptor(unsigned index) const
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += size_t(descriptor_stride) * index;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE view(unsigned slice = 0, bool srgb = false, unsigned level = 0) const
    {
        return descriptor(slice + slices * (level + (srgb ? mips : 0)));
    }
};

struct Texture {
    std::shared_ptr<TargetRange> placement;
    ComPtr<ID3D12Resource> gpu;
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    uint64_t size = 0, row_bytes = 0;
    uint64_t handle = 0;
    unsigned rows = 0;
    bool ready = false, uploaded = false, linear_checked = false;
    std::vector<std::byte> linear_shadow;
    bool gpu_written = false;
    uint64_t linear_ticket = 0;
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

D3D12_RECT scissor_rect(const DrawRegion &region, uint32_t width, uint32_t height)
{
    if (!region.scissor_set) return {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    const auto &s = region.scissor;
    const auto left = std::clamp<int64_t>(s.x, 0, width);
    const auto top = std::clamp<int64_t>(s.y, 0, height);
    return {static_cast<LONG>(left), static_cast<LONG>(top),
            static_cast<LONG>(std::clamp<int64_t>(int64_t(s.x) + s.w, left, width)),
            static_cast<LONG>(std::clamp<int64_t>(int64_t(s.y) + s.h, top, height))};
}

struct Attachment {
    uint64_t serial = 0;
    unsigned slice = 0, level = 0;
    bool srgb = false;
};

struct ComputeImage {
    ID3D12Resource *image;
    ID3D12Resource *storage;
    ColorTarget *color;
    UINT subresource;
    D3D12_CPU_DESCRIPTOR_HANDLE descriptor;
};

struct SubmitPlan {
    unsigned minimum;
    std::array<unsigned, 6> draws;
};

// A partial plan must never leave a command list without a threshold.
std::vector<SubmitPlan> submit_plans(const char *value)
{
    std::vector<SubmitPlan> plans;
    if (!value || std::string_view(value) == "0") return plans;
    std::istringstream input(value);
    while (input >> std::ws && !input.eof()) {
        SubmitPlan plan{};
        if (!(input >> plan.minimum) || (!plans.empty() && plan.minimum <= plans.back().minimum))
            return {};
        unsigned previous = 0;
        for (auto &draw : plan.draws) {
            if (!(input >> draw) || draw <= previous || draw >= plan.minimum) return {};
            previous = draw;
        }
        plans.push_back(plan);
    }
    return plans;
}

// Smooth the draw count independently for each queue and readback segment.
// Require a long preceding segment even when the average is still high.
constexpr const SubmitPlan *select_submit_plan(std::span<const SubmitPlan> plans, unsigned previous, unsigned &average)
{
    if (plans.empty()) return nullptr;
    average = average < plans.front().minimum ? previous :
        static_cast<unsigned>((3ull * average + previous + 2) / 4);
    if (previous < plans.front().minimum) return nullptr;
    const SubmitPlan *selected = nullptr;
    for (const auto &plan : plans)
        if (average >= plan.minimum) selected = &plan;
    return selected;
}

static_assert([] {
    constexpr SubmitPlan plans[]{{100, {10, 20, 30, 40, 50, 60}}, {200, {20, 40, 60, 80, 100, 120}}};
    unsigned average = 0;
    return select_submit_plan(plans, 220, average) == plans + 1 &&
           select_submit_plan(plans, 160, average) == plans + 1 && average == 205 &&
           select_submit_plan(plans, 150, average) == plans && average == 191 &&
           !select_submit_plan(plans, 99, average) && !select_submit_plan({}, 200, average);
}());

// If even the last planned split falls in the opening third, cheap draws
// can exhaust all six submissions before the expensive passes begin.
// Require both a long previous segment and a sustained high draw count.
constexpr bool spread_submissions(unsigned previous, unsigned average, unsigned last)
{
    const unsigned draws = std::min(previous, average);
    return draws >= 2800 && last <= draws / 3;
}

constexpr std::array<unsigned, 6> long_segment_draws(unsigned draws)
{
    const auto percent = [draws](unsigned value) { return unsigned(uint64_t(draws) * value / 100); };
    return {draws / 6, draws / 3, draws / 2, percent(62), percent(74), percent(86)};
}

static_assert(!spread_submissions(1700, 5000, 896));
static_assert(!spread_submissions(5000, 1700, 896));
static_assert(!spread_submissions(5000, 5000, 2400));
static_assert(spread_submissions(5000, 5000, 896));
static_assert(long_segment_draws(6000) == std::array<unsigned, 6>{1000, 2000, 3000, 3720, 4440, 5160});

// A long render pass can cross both adaptive thresholds. If at least
// one planned batch remains, divide the remaining draws between the
// second prefix and the final list instead of submitting adjacent binds.
constexpr unsigned space_second_submit(unsigned previous, unsigned first, unsigned second)
{
    if (first < second || previous <= first || previous - first < second / 2) return second;
    return first + (previous - first) / 2;
}

// After an early final split, leave room for two useful batches before
// the scheduled endpoint. Avoid a tiny list after either recent split.
constexpr unsigned recovery_split(unsigned submitted, unsigned previous, unsigned last)
{
    const auto start = std::max(submitted, previous);
    if (start >= last || last - start < 240) return 0;
    return std::max(submitted + 64, previous + 32);
}

static_assert(recovery_split(200, 320, 640) == 352);
static_assert(recovery_split(400, 320, 640) == 464);
static_assert(recovery_split(401, 320, 640) == 0);
static_assert(recovery_split(100, 420, 640) == 0);
static_assert(recovery_split(640, 320, 640) == 0);

constexpr unsigned recovery_end(unsigned first, unsigned last)
{
    // Late in a long pass, recording the next batch of compute work
    // can outlast the first recovery list. Submit a shorter batch if
    // there is still room for at least 96 draws before the old endpoint.
    if (first >= 560 && first < last && last - first >= 144) return first + 48;
    return last;
}

static_assert(recovery_end(559, 896) == 896);
static_assert(recovery_end(560, 703) == 703);
static_assert(recovery_end(560, 704) == 608);
static_assert(recovery_end(604, 896) == 652);
static_assert(recovery_end(897, 896) == 896);

constexpr bool upload_burst(unsigned limit, unsigned submitted, unsigned uploads)
{
    return limit == 2 && submitted == 2 && uploads >= 16;
}

// The readback fence leaves the queue empty. Start the next segment with
// a short list at a pass boundary, ahead of the normal one-third split.
constexpr unsigned post_readback_prefix(unsigned draws)
{
    return draws < 144 ? 0u : std::min(draws / 8, 48u);
}

// Only cache complete, explicitly validated spans. Windows protects guest
// pages in 4 KiB units. Do not include pages untouched by the request.
struct ReadablePages {
    struct Span { uint64_t first, limit; };
    std::array<Span, 1024> slots{};

    constexpr void clear() { slots.fill({}); }

    template<class Check>
    constexpr bool covers(uint64_t address, uint64_t end, Check check)
    {
        constexpr uint64_t mask = 4095;
        if (end <= address || end > UINT64_MAX - mask) return false;
        auto &span = slots[((address >> 12) ^ (address >> 22)) & (slots.size() - 1)];
        if (address >= span.first && end <= span.limit) return true;
        const auto first = address & ~mask, limit = (end + mask) & ~mask;
        if (!check(first, limit - first)) return false;
        span = {first, limit};
        return true;
    }
};

static_assert([] {
    ReadablePages pages;
    unsigned calls = 0;
    const auto check = [&](uint64_t address, uint64_t size) {
        ++calls;
        return (address == 0x1000 || address == 0x400000) && size == 4096;
    };
    if (!pages.covers(0x1001, 0x2000, check) || !pages.covers(0x1000, 0x1004, check) || calls != 1)
        return false;
    if (pages.covers(0x1fff, 0x2001, check) || pages.covers(UINT64_MAX - 4, UINT64_MAX, check) || calls != 2)
        return false;
    // Both addresses select slot 1. A collision must revalidate the range.
    if (!pages.covers(0x400000, 0x400001, check) || !pages.covers(0x1001, 0x1002, check) || calls != 4)
        return false;
    pages.clear();
    return pages.covers(0x1000, 0x2000, check) && calls == 5;
}());

static_assert(post_readback_prefix(143) == 0);
static_assert(post_readback_prefix(144) == 18);
static_assert(post_readback_prefix(272) == 34);
static_assert(post_readback_prefix(599) == 48);

static_assert(upload_burst(2, 2, 16));
static_assert(!upload_burst(2, 2, 15));
static_assert(!upload_burst(2, 1, 32));
static_assert(!upload_burst(2, 3, 32));
static_assert(!upload_burst(3, 2, 32));

static_assert(space_second_submit(900, 450, 400) == 675);
static_assert(space_second_submit(900, 150, 400) == 400);
static_assert(space_second_submit(600, 500, 400) == 400);
static_assert(space_second_submit(0, 200, 192) == 192);

struct ReplayState {
    bool count_samples = false;
    uint64_t samples_passed = 0;
    std::array<unsigned, 8> segment_draws{};
    std::array<unsigned, 8> average_draws{};
    const prog_t *compute = nullptr;
    const prog_t *vertex = nullptr;
    const prog_t *fragment = nullptr;
    uint64_t compute_serial = 0, vertex_serial = 0, fragment_serial = 0;
    unsigned target_count = 0;
    std::array<Attachment, 8> colors{};
    Attachment depth{};
    std::array<std::array<uint64_t, 128>, 6> texture_handles{};
    std::array<std::array<uint64_t, 32>, 6> image_handles{};
    dpool_t texture_pool{}, sampler_pool{};
    p_bind_vattr attributes{};
    p_bind_vstream streams{};
    std::array<NVNbufferRange, 16> vertex_buffers{};
    std::array<std::array<NVNbufferRange, 16>, 6> uniform_buffers{};
    color_st color{0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS};
    std::array<blend_st, 8> blend = [] {
        std::array<blend_st, 8> targets{};
        for (unsigned i = 0; i < targets.size(); ++i)
            targets[i] = {i, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO,
                          NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD, 0, 0, 0};
        return targets;
    }();
    chmask_st channels{0xffffffff};
    poly_st polygon{NVN_FACE_NONE, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0};
    ms_st samples{};
    ds_st depth_stencil{};
    p_poly_offset offset{};
    p_blend_color blend_color{};
    std::array<std::array<NVNbufferRange, DMSH_C0_SSBO_SLOTS>, 6> storage_buffers{};
    p_prim_restart restart{};
    std::array<std::array<int, 3>, 2> stencil{{{255, 255, 0}, {255, 255, 0}}};
    DrawRegion region{};
    int64_t copy_row_stride = 0;
    bool draw_enabled = true, depth_clamp = false, discard = false;
    bool near_minus_w = false;
    float alpha_ref = 0;

    ReplayState()
    {
    }
};

struct FrameTiming {
    bool active = std::getenv("DM_HORIZON_TIMING") != nullptr;
    bool interval_only = std::getenv("DM_D3D12_FRAME_INTERVALS") != nullptr;
    bool trace_hitches = active && std::getenv("DM_D3D12_HITCH_TIMING") != nullptr;
    bool profile_sizes = active && std::getenv("DM_D3D12_PASS_SIZES") != nullptr;
    unsigned pass_draws = 0, busiest_draws = 0;
    std::pair<UINT, UINT> busiest_size{};
    std::map<std::pair<UINT, UINT>, unsigned> size_counts;
    bool profile_gpu = active && std::getenv("DM_D3D12_GPU_TIMING") != nullptr;
    int64_t first = 0, encode = 0, submit_wait = 0, present_wait = 0, pace = 0, dxgi = 0;
    int64_t interval_start = 0, submit_cpu = 0, fence_wait = 0, submit_finish = 0, temporary_release = 0;
    int64_t submit_entry = 0, submit_return = 0;
    int64_t before_submit = 0, after_submit = 0, recycle = 0, publish = 0;
    int64_t texture_reset = 0, texture_finish = 0;
    uint64_t registered_textures = 0, temporary_count = 0;
    unsigned submit_calls = 0, submit_phase_samples = 0;
    unsigned async_game_submits = 0;
    std::array<int64_t, 120> intervals{};
    double gpu_segment_ms = 0, gpu_feedback_ms = 0, gpu_split_gap_ms = 0;
    unsigned gpu_feedback_timed = 0, gpu_feedback_omitted = 0;
    uint64_t guest_readback_bytes = 0;
    unsigned guest_timestamp_reports = 0, guest_readback_segments = 0, guest_lists = 0;
    double guest_timestamp_pair_ms = 0;
    unsigned guest_timestamp_pairs = 0;
    unsigned read_only_storage_draws = 0;
    unsigned compute_images_created = 0, compute_images_reused = 0;
    unsigned single_vsync_presents = 0;
    unsigned frames = 0, submits = 0, draws = 0, heaps = 0;
    unsigned storage_created = 0, storage_reused = 0, storage_readbacks = 0;
    unsigned depth_aliases = 0;
    unsigned early_submits = 0;
    int64_t pooled_release_cost = 0;
    unsigned deferred_presents = 0, present_allocator_waits = 0, dxgi_vsync_presents = 0;
    int64_t present_allocator_wait = 0;
    uint64_t upload = 0;
    unsigned depth_allocations = 0, depth_reuses = 0;
    UINT64 peak_target_pool = 0;
    unsigned placed_targets = 0, target_heaps = 0, target_fallbacks = 0;
    unsigned target_evictions = 0;
    int64_t depth_cost = 0;
    unsigned targets = 0, target_reuses = 0, textures = 0, uploads = 0, releases = 0;
    int64_t target_cost = 0, texture_cost = 0, upload_cost = 0, release_cost = 0;
    unsigned pipeline_builds = 0, storage_uploads = 0;
    unsigned pipeline_cache_hits = 0;
    int64_t pipeline_cost = 0, pipeline_load_cost = 0, storage_cost = 0, binding_cost = 0;
    // Root CBV, reflected UBO, storage, sampled view and sampler.
    std::array<int64_t, 5> binding_bucket_cost{};
    std::array<unsigned, 5> binding_bucket_calls{};
    unsigned binding_sample_frames = 0;
    unsigned sampled_descriptor_hits = 0;
    unsigned sampled_slice_copies = 0, sampled_slice_reuses = 0;
    unsigned feedback_builds = 0, feedback_reuses = 0, feedback_returns = 0;
    int64_t feedback_creation = 0;
    UINT64 feedback_idle_peak = 0;
    int64_t vertex_cost = 0, packed_vertex_cost = 0, vertex_bind_cost = 0, draw_setup_cost = 0, draw_emit_cost = 0;
    int64_t input_storage_cost = 0, input_lookup_cost = 0, input_validate_cost = 0, input_upload_cost = 0;
    uint64_t input_upload_bytes = 0;
    unsigned input_storage_hits = 0, input_upload_hits = 0, input_upload_misses = 0, input_sample_frames = 0;
    unsigned compact_draws = 0;
    unsigned projected_draws = 0;
    uint64_t projected_indices_saved = 0;
    std::array<int64_t, 256> opcode_cost{};
    std::array<uint64_t, 256> opcode_calls{};
    struct HitchSample {
        int64_t encode = 0, submit_wait = 0, pipeline_cost = 0, texture_cost = 0, upload_cost = 0, binding_cost = 0;
        unsigned pipelines = 0, texture_uploads = 0, draws = 0;
        int64_t pipeline_load_cost = 0, dxgi = 0, present_wait = 0;
        unsigned pipeline_hits = 0;
        int64_t color = 0, depth = 0, vertex = 0, setup = 0, issue = 0, storage = 0;
        unsigned colors = 0, depths = 0, feedback = 0;
        int64_t submit_cpu = 0, fence_wait = 0, finish = 0, release = 0;
        double gpu_span = 0, gpu_gap = 0;
        unsigned placed = 0, heaps = 0, fallbacks = 0;
    };
    HitchSample previous{};

    int64_t now() const
    {
        LARGE_INTEGER counter{};
        if (active) QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    static int64_t frame_stamp()
    {
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    void frame(uint64_t presented, int64_t stamp)
    {
        if (!active && !interval_only) return;
        if (!first) first = stamp;
        intervals[frames] = interval_start ? stamp - interval_start : 0;
        interval_start = stamp;
        if (trace_hitches) {
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            const auto milliseconds = [&](int64_t value) { return 1000.0 * value / frequency.QuadPart; };
            const auto duration = milliseconds(intervals[frames]);
            // Keep fast upload bursts visible when comparing against hitches.
            if (duration < 24 && uploads - previous.texture_uploads >= 32)
                std::printf("[timing] Frame %llu burst %.2f ms, record %.2f ms, submit %.2f ms, "
                            "texture allocation %.2f ms, texture uploads %u (%.2f ms), %u draws\n",
                            static_cast<unsigned long long>(presented), duration,
                            milliseconds(encode - previous.encode), milliseconds(submit_wait - previous.submit_wait),
                            milliseconds(texture_cost - previous.texture_cost), uploads - previous.texture_uploads,
                            milliseconds(upload_cost - previous.upload_cost), draws - previous.draws);
            if (duration >= 24)
                std::printf("[timing] Frame %llu hitch %.2f ms, record %.2f ms, submit %.2f ms, PSOs %u (%.2f ms), texture allocation %.2f ms, texture uploads %u (%.2f ms), bindings %.2f ms, %u draws, "
                            "library hits %u (%.2f ms), present copy %.2f ms, DXGI %.2f ms\n",
                            static_cast<unsigned long long>(presented), duration,
                            milliseconds(encode - previous.encode), milliseconds(submit_wait - previous.submit_wait),
                            pipeline_builds - previous.pipelines, milliseconds(pipeline_cost - previous.pipeline_cost),
                            milliseconds(texture_cost - previous.texture_cost), uploads - previous.texture_uploads,
                            milliseconds(upload_cost - previous.upload_cost), milliseconds(binding_cost - previous.binding_cost),
                            draws - previous.draws, pipeline_cache_hits - previous.pipeline_hits,
                            milliseconds(pipeline_load_cost - previous.pipeline_load_cost),
                            milliseconds(present_wait - previous.present_wait), milliseconds(dxgi - previous.dxgi));
            // These counters overlap (for example, storage inside bindings).
            // Report differences before the 120-presentation reset.
            if (duration >= 24)
                std::printf("[timing] Frame %llu replay costs: color %u new (%.2f ms), depth %u new (%.2f ms), "
                            "feedback %u new, vertex %.2f ms, setup %.2f ms, issue %.2f ms, storage %.2f ms\n",
                            static_cast<unsigned long long>(presented), targets - previous.colors,
                            milliseconds(target_cost - previous.color), depth_allocations - previous.depths,
                            milliseconds(depth_cost - previous.depth), feedback_builds - previous.feedback,
                            milliseconds(vertex_cost - previous.vertex), milliseconds(draw_setup_cost - previous.setup),
                            milliseconds(draw_emit_cost - previous.issue), milliseconds(storage_cost - previous.storage));
            if (duration >= 24 && (placed_targets != previous.placed || target_fallbacks != previous.fallbacks))
                std::printf("[timing] Frame %llu attachment placement: %u placed, %u heaps, %u committed fallbacks\n",
                            static_cast<unsigned long long>(presented), placed_targets - previous.placed,
                            target_heaps - previous.heaps, target_fallbacks - previous.fallbacks);
            if (duration >= 24 && profile_gpu)
                std::printf("[timing] Frame %llu game submission: close/submit/signal %.2f ms, CPU fence wait %.2f ms, "
                            "host completion %.2f ms (temporary release %.2f ms), GPU span %.2f ms including list gaps %.2f ms\n",
                            static_cast<unsigned long long>(presented), milliseconds(submit_cpu - previous.submit_cpu),
                            milliseconds(fence_wait - previous.fence_wait), milliseconds(submit_finish - previous.finish),
                            milliseconds(temporary_release - previous.release), gpu_segment_ms - previous.gpu_span, gpu_split_gap_ms - previous.gpu_gap);
            previous = {encode, submit_wait, pipeline_cost, texture_cost, upload_cost, binding_cost,
                        pipeline_builds, uploads, draws, pipeline_load_cost, dxgi, present_wait, pipeline_cache_hits,
                        target_cost, depth_cost, vertex_cost, draw_setup_cost, draw_emit_cost, storage_cost,
                        targets, depth_allocations, feedback_builds, submit_cpu, fence_wait, submit_finish, temporary_release,
                        gpu_segment_ms, gpu_split_gap_ms, placed_targets, target_heaps, target_fallbacks};
        }
        if (profile_sizes) {
            // Count a single color pass per presentation. A zero size denotes
            // no color draws. An attachment extent may differ from the viewport.
            ++size_counts[busiest_size];
            busiest_size = {};
            pass_draws = busiest_draws = 0;
        }
        if (++frames < intervals.size()) return;
        if (profile_sizes) {
            std::printf("[timing] Busiest color pass through frame %llu:", static_cast<unsigned long long>(presented));
            for (const auto &[extent, count] : size_counts)
                std::printf(" %ux%u=%u", extent.first, extent.second, count);
            std::puts("");
        }
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        const auto ms = [&](int64_t value) { return 1000.0 * value / frequency.QuadPart / frames; };
        std::sort(intervals.begin(), intervals.end());
        if (active)
            std::printf("[timing] %.2f ms/frame, graphics record %.2f ms, submit/fence %.2f ms, present copy/fence %.2f ms, pacing %.2f ms, DXGI Present %.2f ms, %u submits, %u draws, %u descriptor heaps, %.2f MiB upload per frame\n",
                        ms(stamp - first), ms(encode), ms(submit_wait), ms(present_wait), ms(pace), ms(dxgi),
                        submits / frames, draws / frames, heaps / frames, double(upload) / frames / (1024 * 1024));
        const auto median = (intervals[frames / 2 - 1] + intervals[frames / 2]) / 2;
        const auto p95 = intervals[(frames * 95 + 99) / 100 - 1];
        std::printf("[timing] Host present intervals: P50 %.2f ms, P95 %.2f ms, mean %.2f ms\n",
                    ms(median) * frames, ms(p95) * frames, ms(stamp - first));
        if (!active) {
            std::fflush(stdout);
            frames = 0;
            first = stamp;
            return;
        }
        if (storage_uploads)
            std::printf("[timing] Shader storage: %u created, %u reused, %u readback allocations in %u frames\n",
                        storage_created, storage_reused, storage_readbacks, frames);
        if (depth_aliases)
            std::printf("[timing] Live depth storage aliases: %u in %u frames\n", depth_aliases, frames);
        if (early_submits)
            std::printf("[timing] Early D3D12 submissions: %u in %u frames\n", early_submits, frames);
        if (pooled_release_cost)
            std::printf("[timing] Per frame: %.2f ms unused resource pool releases\n", ms(pooled_release_cost));
        if (async_game_submits)
            std::printf("[timing] Deferred game submissions %u/%u\n", async_game_submits, submits);
        if (deferred_presents)
            std::printf("[timing] Deferred present copies: %u, %u allocator waits (%.2f ms/frame)\n",
                        deferred_presents, present_allocator_waits, ms(present_allocator_wait));
        if (dxgi_vsync_presents)
            std::printf("[timing] DXGI-paced presentations: %u in %u frames\n", dxgi_vsync_presents, frames);
        if (profile_gpu)
            std::printf("[timing] Game submissions per frame: close/submit/signal %.2f ms, CPU fence wait %.2f ms, host completion %.2f ms, GPU span %.2f ms including feedback copies %.2f ms (%.1f measured, %.1f omitted)\n",
                        ms(submit_cpu), ms(fence_wait), ms(submit_finish), gpu_segment_ms / frames,
                        gpu_feedback_ms / frames, double(gpu_feedback_timed) / frames,
                        double(gpu_feedback_omitted) / frames);
        if (profile_gpu && submit_phase_samples)
            std::printf("[timing] Single-submit phase means: previous present to submit %.3f ms, submit return to present %.3f ms (%u samples), recycle %.3f ms/frame, publish %.3f ms/frame\n",
                        ms(before_submit) * frames / submit_phase_samples,
                        ms(after_submit) * frames / submit_phase_samples,
                        submit_phase_samples, ms(recycle), ms(publish));
        if (profile_gpu && registered_textures)
            std::printf("[timing] Sampled texture state per frame: %.1f registered, reset %.3f ms, complete %.3f ms, release of %.1f temporary resources %.3f ms\n",
                        double(registered_textures) / frames,
                        ms(texture_reset), ms(texture_finish), double(temporary_count) / frames,
                        ms(temporary_release));
        if (profile_gpu && early_submits)
            std::printf("[timing] GPU time between D3D12 command lists: %.2f ms/frame\n",
                        gpu_split_gap_ms / frames);
        if (profile_gpu)
            std::printf("[timing] Guest readback per frame: %.1f segments, %.1f timestamp reports, %.1f KiB of buffer data\n",
                        double(guest_readback_segments) / frames, double(guest_timestamp_reports) / frames,
                        double(guest_readback_bytes) / frames / 1024);
        if (read_only_storage_draws)
            std::printf("[timing] Read-only pixel storage %u draws\n", read_only_storage_draws);
        if (guest_timestamp_pairs)
            std::printf("[timing] Guest timestamp pairs: %.3f ms mean (%u pairs)\n",
                        guest_timestamp_pair_ms / guest_timestamp_pairs, guest_timestamp_pairs);
        if (profile_gpu)
            std::printf("[timing] %.1f guest lists/frame, %u/%u presents with interval <= 1\n",
                        double(guest_lists) / frames, single_vsync_presents, frames);
        if (compute_images_created || compute_images_reused)
            std::printf("[timing] Compute image staging: %u allocations and %u reuses in %u frames\n",
                        compute_images_created, compute_images_reused, frames);
        std::printf("[timing] Per frame: %.1f targets (%.2f ms), %.1f sampled textures (%.2f ms), %.1f texture uploads (%.2f ms), %.1f texture releases (%.2f ms)\n",
                    double(targets) / frames, ms(target_cost), double(textures) / frames, ms(texture_cost),
                    double(uploads) / frames, ms(upload_cost), double(releases) / frames, ms(release_cost));
        if (placed_targets || target_fallbacks)
            std::printf("[timing] Placed attachments: %u resources, %u new heaps, %u committed fallbacks\n",
                        placed_targets, target_heaps, target_fallbacks);
        if (peak_target_pool)
            std::printf("[timing] Idle attachment peak %.2f MiB, %u pressure evictions\n",
                        double(peak_target_pool) / (1024 * 1024), target_evictions);
        if (depth_allocations || depth_reuses)
            std::printf("[timing] Per frame: %.1f new and %.1f reused depth targets (%.2f ms)\n",
                        double(depth_allocations) / frames, double(depth_reuses) / frames, ms(depth_cost));
        if (target_reuses) std::printf("[timing] Per frame: %.1f reused color targets\n", double(target_reuses) / frames);
        std::printf("[timing] Per frame: %.1f native pipelines built (%.2f ms), %.1f shader storage uploads (%.2f ms), reflected resource binding %.2f ms\n",
                    double(pipeline_builds) / frames, ms(pipeline_cost), double(storage_uploads) / frames,
                    ms(storage_cost), ms(binding_cost));
        if (pipeline_cache_hits)
            std::printf("[timing] D3D12 pipeline library: %u hits in %u frames (%.2f ms/frame)\n",
                        pipeline_cache_hits, frames, ms(pipeline_load_cost));
        if (binding_sample_frames) {
            constexpr std::array names{"root CBV", "guest UBO", "storage", "sampled views", "samplers"};
            std::printf("[timing] Binding sample (%u frames):", binding_sample_frames);
            for (size_t i = 0; i < names.size(); ++i) {
                const double cost = 1000.0 * binding_bucket_cost[i] / frequency.QuadPart / binding_sample_frames;
                const double calls = double(binding_bucket_calls[i]) / binding_sample_frames;
                std::printf(" %s %.2f ms/%.1f;", names[i], cost, calls);
            }
            std::printf("\n");
        }
        if (compact_draws)
            std::printf("[timing] Compact position draws per frame: %.1f\n", double(compact_draws) / frames);
        if (projected_draws)
            std::printf("[timing] Projected positions per frame: %.1f draws, %.0f indices omitted\n",
                        double(projected_draws) / frames, double(projected_indices_saved) / frames);
        if (sampled_descriptor_hits)
            std::printf("[timing] Per frame: %.1f sampled descriptor fast hits\n",
                        double(sampled_descriptor_hits) / frames);
        if (profile_gpu && sampled_slice_copies)
            std::printf("[timing] Sampled array slices copied to 2D textures per frame: %.1f, %.1f reused destinations\n",
                        double(sampled_slice_copies) / frames, double(sampled_slice_reuses) / frames);
        if (feedback_builds || feedback_returns || feedback_idle_peak)
            std::printf("[timing] Feedback snapshots: %u created (%.3f ms total), %u recovered, idle peak %.2f MiB\n",
                        feedback_builds, ms(feedback_creation) * frames, feedback_returns,
                        double(feedback_idle_peak) / (1024 * 1024));
        if (feedback_builds || feedback_reuses)
            std::printf("[timing] Per frame: %.1f new and %.1f reused render feedback snapshots\n",
                        double(feedback_builds) / frames, double(feedback_reuses) / frames);
        std::printf("[timing] Per frame: draw setup %.2f ms, vertex preparation %.2f ms (signed packed %.2f ms, input assembler %.2f ms), draw issue %.2f ms\n",
                    ms(draw_setup_cost), ms(vertex_cost), ms(packed_vertex_cost), ms(vertex_bind_cost), ms(draw_emit_cost));
        if (input_sample_frames) {
            const double samples = input_sample_frames;
            const auto sampled_ms = [&](int64_t ticks) { return ms(ticks) * frames / samples; };
            std::printf("[timing] Vertex and index input per sampled frame (%u): storage lookup %.2f ms (%.1f hits), "
                        "snapshot lookup %.2f ms (%.1f hits), validation %.2f ms, %.2f ms upload (%.1f uploads, %.2f MiB)\n",
                        input_sample_frames, sampled_ms(input_storage_cost), input_storage_hits / samples,
                        sampled_ms(input_lookup_cost), input_upload_hits / samples, sampled_ms(input_validate_cost),
                        sampled_ms(input_upload_cost), input_upload_misses / samples,
                        input_upload_bytes / (samples * 1024 * 1024));
        }
        std::printf("[timing] NVN replay:");
        for (unsigned op = 0; op < opcode_cost.size(); ++op) {
            if (ms(opcode_cost[op]) >= 0.5)
                std::printf(" %u=%.2fms/%.1f", op, ms(opcode_cost[op]), double(opcode_calls[op]) / frames);
        }
        std::puts("");
        std::fflush(stdout);
        *this = FrameTiming{};
        first = stamp;
        interval_start = stamp;
    }
};

constexpr uint32_t graphics_alpha_test = 1u << 8;

struct GuestPipelineKey {
    std::array<uint32_t, 16> attributes{};
    std::array<uint32_t, 16> divisors{};
    std::array<uint64_t, 8> blends{};
    uint32_t color = 0, polygon = 0, mask = 0;
    unsigned target_count = 0;
    std::array<DXGI_FORMAT, 8> target_formats{};
    DXGI_FORMAT depth_format{};
    uint64_t depth_stencil = 0;
    std::array<int, 2> stencil_masks{};
    int depth_bias = 0;
    uint32_t slope_bias = 0, bias_clamp = 0;
    uint8_t depth_clamp = 0, lower_left = 0, point_geometry = 0;
    D3D12_PRIMITIVE_TOPOLOGY_TYPE topology{};
    D3D12_INDEX_BUFFER_STRIP_CUT_VALUE strip_cut{};
    template<class F> void fields(F visit)
    {
        visit(attributes);
        visit(divisors);
        visit(blends);
        visit(color);
        visit(polygon);
        visit(mask);
        visit(target_count);
        visit(target_formats);
        visit(depth_format);
        visit(depth_stencil);
        visit(stencil_masks);
        visit(depth_bias);
        visit(slope_bias);
        visit(bias_clamp);
        visit(depth_clamp);
        visit(lower_left);
        visit(point_geometry);
        visit(topology);
        visit(strip_cut);
    }
    template<class F> void fields(F visit) const
    {
        auto copy = *this;
        copy.fields(visit);
    }
    auto operator<=>(const GuestPipelineKey &) const = default;
};

class GraphicsPipelineCache {
public:
    GraphicsPipelineCache(ID3D12Device *device, const wchar_t *path, IDXGIFactory4 *factory) : path_(path), device_(device)
    {
        factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter_));
        if (const auto *mode = std::getenv("DM_D3D12_STARTUP_PIPELINES")) mode_ = mode;
        D3D12_FEATURE_DATA_SHADER_CACHE support{};
        if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE, &support, sizeof(support))) ||
            !(support.SupportFlags & D3D12_SHADER_CACHE_SUPPORT_LIBRARY))
            return;
        ComPtr<ID3D12Device1> library_device;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&library_device)))) return;
        std::ifstream input(path_, std::ios::binary | std::ios::ate);
        if (input) {
            const auto size = input.tellg();
            if (size > 0 && size <= static_cast<std::streamoff>(max_size)) {
                data_.resize(static_cast<size_t>(size));
                input.seekg(0);
                if (!input.read(reinterpret_cast<char *>(data_.data()), size)) data_.clear();
            }
        }
        if (data_.empty() || FAILED(library_device->CreatePipelineLibrary(data_.data(), data_.size(),
                                                                          IID_PPV_ARGS(&library_)))) {
            data_.clear();
            if (FAILED(library_device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&library_)))) return;
        }
        std::printf("[timing] D3D12 pipeline library opened with %zu bytes\n", data_.size());
    }

    explicit operator bool() const { return bool(library_); }

    void set_pipeline_notice(PipelineNotice notice) { notice_ = notice; }

    ~GraphicsPipelineCache()
    {
        if (worker_.joinable()) {
            {
                const std::lock_guard guard(lock_);
                stop_ = true;
            }
            wake_.notify_all();
            worker_.join();
            for (auto &helper : helpers_) if (helper.joinable()) helper.join();
        }
        if (save_.valid()) save_.wait();
    }

    static uint64_t signature(const GuestPipelineKey &key, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc,
                              const GraphicsShader &vertex, const GraphicsShader &fragment)
    {
        uint64_t hash = 14695981039346656037ull;
        const auto bytes = [&](std::span<const std::byte> data) {
            for (const auto value : data) {
                hash ^= std::to_integer<uint8_t>(value);
                hash *= 1099511628211ull;
            }
        };
        const auto values = [&](const auto &...value) { (bytes(std::as_bytes(std::span(&value, 1))), ...); };
        constexpr uint32_t version = 2;
        values(version);
        key.fields([&](const auto &value) { values(value); });
        values(vertex.inputs, vertex.vertex_types,
               vertex.nvn2, fragment.nvn2);
        for (const auto shader : {desc.VS, desc.PS, desc.GS}) {
            values(shader.BytecodeLength);
            bytes({static_cast<const std::byte *>(shader.pShaderBytecode), shader.BytecodeLength});
        }
        values(vertex.bindings.size(), fragment.bindings.size());
        bytes(std::as_bytes(vertex.bindings));
        bytes(std::as_bytes(fragment.bindings));
        return hash;
    }

    using ShaderPair = std::array<char, 32>;
    static ShaderPair pair_of(const GraphicsShader &vertex, const GraphicsShader &fragment)
    {
        ShaderPair names{};
        if (vertex.name.size() == 16 && fragment.name.size() == 16) {
            std::memcpy(names.data(), vertex.name.data(), 16);
            std::memcpy(names.data() + 16, fragment.name.data(), 16);
        }
        return names;
    }

    // A zero second name is reserved for compute in the fixed-size recipe.
    static ShaderPair compute_name(const GraphicsShader &shader)
    {
        ShaderPair names{};
        if (shader.name.size() == 16) std::memcpy(names.data(), shader.name.data(), 16);
        return names;
    }

    static uint64_t compute_signature(const GraphicsShader &shader)
    {
        uint64_t hash = 14695981039346656037ull;
        const auto mix = [&](std::span<const std::byte> data) {
            for (const auto value : data) {
                hash ^= std::to_integer<uint8_t>(value);
                hash *= 1099511628211ull;
            }
        };
        const uint64_t header[] = {0x43530001, shader.code.size(), shader.bindings.size(), shader.nvn2};
        mix(std::as_bytes(std::span(header)));
        mix(shader.code);
        mix(std::as_bytes(shader.bindings));
        return hash;
    }

    struct Recipe {
        ShaderPair names{};
        uint64_t signature = 0;
        GuestPipelineKey key{};
        size_t order = 0; // Derived from file position, never serialized.

        // Keep pointers, bytecode and compiler padding out of the sidecar.
        template<class F> void fields(F visit)
        {
            visit(names);
            visit(signature);
            key.fields(visit);
        }
    };

    // Continuously changing slope bias can produce thousands of one-use
    // states. Bound new learning and live speculation per family. Explicit
    // full prewarm still checks every distinct state from an older history.
    bool admit_recipe(const Recipe &recipe, bool full_history = false)
    {
        if (known_.contains(recipe.signature)) return false;
        if (recipe.key.slope_bias) {
            auto family = recipe.key;
            family.slope_bias = 0;
            auto &count = slope_variants_[{recipe.names, family}];
            if (!full_history && count >= 2) return false;
            ++count;
        }
        known_.insert(recipe.signature);
        return true;
    }

    void read_recipes()
    {
        const auto *warmup = std::getenv("DM_D3D12_PIPELINE_WARMUP");
        if (!warmup || std::string_view(warmup) == "0") return;
        const bool full_history = mode_ == "full" || mode_ == "history" || mode_ == "background";
        auto path = path_;
        path += L".warm-v1";
        std::ifstream file(path, std::ios::binary);
        if (file) {
            size_t count = 0;
            size_t graphics = 0, compute = 0;
            while (file.peek() != EOF) {
                if (++count > max_recipes) return;
                Recipe r;
                r.fields([&](auto &value) { file.read(reinterpret_cast<char *>(&value), sizeof(value)); });
                if (!file) return;
                if (r.key.target_count <= 8 && r.key.lower_left <= 1 && r.key.point_geometry <= 1 &&
                    r.key.depth_clamp <= 1 && admit_recipe(r, full_history)) {
                    // Once this cache has observed compute work, trust actual
                    // dispatches instead of rebuilding unused programs on every run.
                    if (!r.names[16]) has_compute_history_ = true;
                    r.order = r.names[16] ? graphics++ : compute++;
                    const auto it = recipes_.emplace(r.names, r);
                    if (lookahead_) ahead_.push_back(&it->second);
                }
            }
            // Older histories appended all compute recipes after the graphics
            // records. Interleave by relative first-use position in each class.
            if (lookahead_) {
                for (auto &[names, recipe] : recipes_)
                    recipe.order *= names[16] ? std::max<size_t>(1, compute) : std::max<size_t>(1, graphics);
            }
            std::stable_sort(ahead_.begin(), ahead_.end(), [](const Recipe *a, const Recipe *b) {
                return a->order < b->order;
            });
            const auto *predict = std::getenv("DM_D3D12_PREDICT_GRAPHICS");
            if (predict && std::string_view(predict) == "1") {
                // Infer a state only when distinct vertex programs used the
                // same fragment shader and every recorded state agrees.
                for (const auto &[names, recipe] : recipes_) {
                    if (!names[16]) continue;
                    auto &group = fragment_states_[std::string_view(names.data() + 16, 16)];
                    if (!group.first) group.first = &recipe;
                    else {
                        if (group.first->key != recipe.key) group.conflict = true;
                        if (group.first->names != names) group.multiple = true;
                    }
                }
            }
            history_records_ = count;
            if (count == max_recipes) return;
            file.close();
        }
        if (known_.size() < max_recipes) output_.open(path, std::ios::binary | std::ios::app);
        std::printf("[timing] D3D12 warmup loaded %zu pipeline states\n", recipes_.size());
    }

    void remember(uint64_t signature, const GuestPipelineKey &key, ShaderPair names)
    {
        if (!output_.is_open() || history_records_ >= max_recipes) return;
        Recipe r{names, signature, key};
        if (!r.names.front() || !admit_recipe(r)) return;
        r.fields([&](const auto &value) { output_.write(reinterpret_cast<const char *>(&value), sizeof(value)); });
        ++history_records_;
        pending_output_ = true;
    }

    struct Job {
        size_t order = 0;
        uint64_t signature = 0;
        GuestPipelineKey key{};
        ShaderPair names{};
        D3D12_COMPUTE_PIPELINE_STATE_DESC compute{};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        std::array<D3D12_INPUT_ELEMENT_DESC, 32> inputs{};
        ComPtr<ID3D12RootSignature> root;
        ComPtr<ID3D12PipelineState> pipeline;
        std::vector<std::byte> code;
        std::once_flag once;
        PipelineNotice notice = nullptr;
        std::atomic<bool> finished{false};
        bool background = false, seed = false;
        bool rebuilt = false, consumed = false;

        void retain_shaders()
        {
            // A program can be finalized before the worker starts loading.
            code.resize(desc.VS.BytecodeLength + desc.PS.BytecodeLength + desc.GS.BytecodeLength);
            auto *next = code.data();
            for (auto *stage : {&desc.VS, &desc.PS, &desc.GS}) {
                if (!stage->BytecodeLength) continue;
                std::memcpy(next, stage->pShaderBytecode, stage->BytecodeLength);
                stage->pShaderBytecode = next;
                next += stage->BytecodeLength;
            }
        }

        void load(ID3D12PipelineLibrary *library, ID3D12Device *worker_device)
        {
            // D3D12 requires synchronization for concurrent loads of the same PSO.
            std::call_once(once, [&] {
                wchar_t name[17];
                swprintf(name, std::size(name), L"%016llx", static_cast<unsigned long long>(signature));
                // A driver change or an interrupted checkpoint can leave a valid
                // recipe without a native library entry. Only the worker builds
                // ahead of demand. A draw claiming the job uses the normal miss path.
                if (compute.pRootSignature) {
                    if (FAILED(library->LoadComputePipeline(name, &compute, IID_PPV_ARGS(&pipeline))) && worker_device)
                        rebuilt = SUCCEEDED(create_notified_pipeline(notice, [&] {
                            return worker_device->CreateComputePipelineState(&compute, IID_PPV_ARGS(&pipeline));
                        }));
                } else if (FAILED(library->LoadGraphicsPipeline(name, &desc, IID_PPV_ARGS(&pipeline))) && worker_device) {
                    rebuilt = SUCCEEDED(create_notified_pipeline(notice, [&] {
                        return worker_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline));
                    }));
                }
                background = worker_device && pipeline;
                std::vector<std::byte>().swap(code);
            });
        }
    };

    bool can_scan(uint64_t signature) const
    {
        return !limited_ && mode_ != "off" && jobs_.size() < max_jobs && !known_.contains(signature) && !jobs_.contains(signature);
    }

    // Cold scans can use the entire helper pool. History alone shares the
    // same queue but leaves more cores for the title and texture decoding.
    void parallelize_scan()
    {
        if (!worker_.joinable()) return;
        for (auto &helper : helpers_)
            if (!helper.joinable()) helper = std::thread([this] { run(); });
    }

    // Skip states already scheduled from the startup batch or live registration.
    const Recipe *next_recipe()
    {
        while (!ahead_.empty()) {
            const auto *recipe = ahead_.front();
            ahead_.pop_front();
            if (!jobs_.contains(recipe->signature)) return recipe;
        }
        return nullptr;
    }

    template<class Prepare>
    void schedule(const Recipe &r, const GraphicsShader &vertex, const GraphicsShader &fragment, Prepare prepare)
    {
        if (limited_ || mode_ == "off" || jobs_.contains(r.signature)) return;
        auto job = std::make_shared<Job>();
        job->order = r.order;
        job->signature = r.signature;
        job->key = r.key;
        job->names = r.names;
        prepare(*job, r.key);
        const auto actual = signature(r.key, job->desc, vertex, fragment);
        if (starting_ && !r.signature) {
            if (jobs_.contains(actual)) return;
            job->signature = actual;
        } else if (actual != r.signature) return;
        job->root = job->desc.pRootSignature;
        job->retain_shaders();
        enqueue(job);
    }

    template<class Prepare>
    void warm(const GraphicsShader &vertex, const GraphicsShader &fragment, Prepare prepare)
    {
        if (limited_ || mode_ == "off" || recipes_.empty()) return;
        const auto names = pair_of(vertex, fragment);
        const auto [begin, end] = recipes_.equal_range(names);
        for (auto it = begin; it != end; ++it)
            schedule(it->second, vertex, fragment, prepare);
        if (begin != end || fragment_states_.empty() || !names[0]) return;
        const auto match = fragment_states_.find(fragment.name);
        if (match == fragment_states_.end() || match->second.conflict || !match->second.multiple) return;
        const auto &key = match->second.first->key;
        uint32_t inputs = 0;
        for (size_t i = 0; i < key.attributes.size(); ++i)
            if (std::bit_cast<va_st>(key.attributes[i]).fmt) inputs |= 1u << i;
        if (vertex.inputs != inputs || key.point_geometry) return;
        // A single fragment shader may have dozens of vertex variants.
        // Keep room for other effects within the shared speculation budget.
        if (match->second.predictions >= 3 || predicted_.contains(names)) return;
        if (predicted_.size() >= 32 || jobs_.size() >= max_recipes) return;
        auto job = std::make_shared<Job>();
        job->order = std::numeric_limits<size_t>::max();
        job->names = names;
        job->key = key;
        prepare(*job, key);
        const auto &desc = job->desc;
        const auto bytes = desc.VS.BytecodeLength + desc.PS.BytecodeLength + desc.GS.BytecodeLength;
        if (bytes > (8u << 20) - speculative_code_bytes_) return;
        job->signature = signature(key, desc, vertex, fragment);
        if (!can_scan(job->signature)) return;
        job->root = desc.pRootSignature;
        job->retain_shaders();
        // A live lookup must match both names, the complete key and the
        // bytecode signature before it can consume or persist this result.
        enqueue(job);
        predicted_.insert(names);
        ++match->second.predictions;
        speculative_code_bytes_ += bytes;
        if (trace_jobs_) std::printf("[timing] D3D12 predicted graphics %016llx\n",
                                     static_cast<unsigned long long>(job->signature));
    }

    void enqueue(const std::shared_ptr<Job> &job)
    {
        job->notice = starting_ ? nullptr : notice_;
        if (starting_) {
            job->seed = issuing_seed_;
            pending_.push_back(job);
        }
        if (!worker_.joinable()) worker_ = std::thread([this] { run(); });
        jobs_.emplace(job->signature, job);
        bool backlog = false;
        {
            const std::lock_guard lock(lock_);
            // Registration often queues hundreds of states before the first
            // presentation. Let earlier observed draws pass later ones.
            if (lookahead_ || !fragment_states_.empty() || (prefetch_compute_ && !has_compute_history_)) {
                const auto position = std::ranges::upper_bound(queue_, job->order, {}, &Job::order);
                queue_.insert(position, job);
            } else {
                queue_.push_back(job);
            }
            backlog = queue_.size() >= 16;
        }
        wake_.notify_one();
        if (backlog && lookahead_ && history_helpers_ && !helpers_[history_helpers_ - 1].joinable()) {
            for (unsigned i = 0; i < history_helpers_; ++i) {
                if (!helpers_[i].joinable()) helpers_[i] = std::thread([this] {
                    // Keep the guest's submit and resource threads responsive
                    // when the driver compiles a long run of history entries.
                    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    run();
                });
            }
            if (trace_jobs_) std::printf("[timing] D3D12 history warmup expanded to %u workers\n",
                                         history_helpers_ + 1);
        }
    }

    template<class Prepare>
    bool warm_compute(const GraphicsShader &shader, Prepare prepare, bool seed = false)
    {
        if (limited_ || mode_ == "off") return false;
        const auto names = compute_name(shader);
        if (!names.front() || (!seed && !prefetch_compute_ && !recipes_.contains(names))) return false;
        const auto key = compute_signature(shader);
        if (jobs_.contains(key)) return false;
        const auto [begin, end] = recipes_.equal_range(names);
        auto match = std::find_if(begin, end, [key](const auto &entry) {
            return entry.second.signature == key;
        });
        const bool speculative = match == end;
        // Compute has no draw-time attachment or vertex layout dependencies.
        // Keep unobserved states behind learned jobs and bound speculative
        // work even if a title registers a large library before its first draw.
        if (speculative && !seed && (!prefetch_compute_ || has_compute_history_ || speculative_compute_ >= 32 ||
                            jobs_.size() >= max_recipes ||
                            shader.code.size() > (8u << 20) - speculative_code_bytes_)) return false;
        auto job = std::make_shared<Job>();
        job->order = speculative ? std::numeric_limits<size_t>::max() : match->second.order;
        job->signature = key;
        job->names = names;
        job->root = prepare();
        job->code.assign(shader.code.begin(), shader.code.end());
        job->compute.pRootSignature = job->root.Get();
        job->compute.CS = {job->code.data(), job->code.size()};
        enqueue(job);
        if (speculative && !seed) {
            ++speculative_compute_;
            speculative_code_bytes_ += shader.code.size();
        }
        return speculative;
    }

    void run()
    {
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(lock_);
                wake_.wait(lock, [&] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                job = std::move(queue_.front());
                queue_.pop_front();
            }
            job->load(library_.Get(), device_.Get());
            job->finished.store(true, std::memory_order_release);
        }
    }

    template<class Descriptor>
    bool load(uint64_t key, const GuestPipelineKey &state, ShaderPair names, const Descriptor &desc,
              ComPtr<ID3D12PipelineState> &pipeline)
    {
        wchar_t name[17];
        swprintf(name, std::size(name), L"%016llx", static_cast<unsigned long long>(key));
        constexpr bool compute = std::is_same_v<Descriptor, D3D12_COMPUTE_PIPELINE_STATE_DESC>;
        if (auto it = jobs_.find(key); it != jobs_.end() &&
            bool(it->second->compute.pRootSignature) == compute &&
            it->second->key == state && it->second->names == names) {
            const auto start = trace_jobs_ ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            it->second->load(library_.Get(), nullptr);
            if (trace_jobs_) {
                const double elapsed = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - start).count();
                if (elapsed >= 1.0) {
                    size_t pending;
                    {
                        const std::lock_guard guard(lock_);
                        pending = queue_.size();
                    }
                    // call_once publishes the winner before either path reads the result.
                    std::printf("[timing] D3D12 history %016llx %s %.2f ms, %zu queued\n",
                                static_cast<unsigned long long>(key),
                                it->second->background ? "worker" : it->second->pipeline ? "foreground" : "miss",
                                elapsed, pending);
                }
            }
            if (it->second->pipeline) {
                pipeline = it->second->pipeline;
                // Only the replay thread updates the library and its checkpoint
                // counters. Do not persist a speculative result until a real draw.
                if (it->second->rebuilt && !it->second->consumed) {
                    it->second->consumed = true;
                    ++recompiled_;
                    store(key, pipeline.Get());
                }
                ++hits_;
                if (it->second->background) ++warmed_;
                return true;
            }
        }
        bool hit;
        if constexpr (compute)
            hit = SUCCEEDED(library_->LoadComputePipeline(name, &desc, IID_PPV_ARGS(&pipeline)));
        else
            hit = SUCCEEDED(library_->LoadGraphicsPipeline(name, &desc, IID_PPV_ARGS(&pipeline)));
        if (hit) ++hits_;
        else ++misses_;
        return hit;
    }

    void store(uint64_t key, ID3D12PipelineState *pipeline)
    {
        wchar_t name[17];
        swprintf(name, std::size(name), L"%016llx", static_cast<unsigned long long>(key));
        if (!full_.load(std::memory_order_relaxed) && stores_ < 16384 &&
            SUCCEEDED(library_->StorePipeline(name, pipeline)))
            ++stores_;
    }

    // Android ProfileManifest accepts 432 and 440 byte pso_skey records.
    // Decode fixed offsets only, never cast foreign pointers or native structs.
    static bool manifest_state(std::string_view hex, Recipe &r)
    {
        if (hex.size() != 864 && hex.size() != 880) return false;
        unsigned char bytes[440]{};
        constexpr std::string_view digits = "0123456789abcdefABCDEF";
        for (size_t i = 0; i < hex.size(); ++i) {
            auto n = digits.find(hex[i]);
            if (n == digits.npos) return false;
            if (n >= 16) n -= 6;
            bytes[i / 2] = (bytes[i / 2] << 4) | n;
        }
        if (bytes[48] || bytes[49] != 1 || bytes[51]) return false;
        for (unsigned offset : {0u, 24u}) {
            const auto *name = reinterpret_cast<const char *>(bytes + offset);
            if (std::string_view(name + 16, 8) != std::string_view("_b\0\0\0\0\0\0", 8)) return false;
            std::memcpy(r.names.data() + (offset ? 16 : 0), name, 16);
        }
        auto word = [&](size_t offset) {
            uint32_t value;
            std::memcpy(&value, bytes + offset, sizeof(value));
            return value;
        };
        if (word(144) > 1 || word(156)) return false;
        auto &k = r.key;
        k.topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        // Metal pixel formats. Unknown formats cannot safely be inferred.
        for (unsigned i = 0; i < 8; ++i) {
            auto &format = k.target_formats[i];
            switch (word(104 + 4 * i)) {
            case 0: continue;
            case 10: format = DXGI_FORMAT_R8_UNORM; break;
            case 20: format = DXGI_FORMAT_R16_UNORM; break;
            case 25: format = DXGI_FORMAT_R16_FLOAT; break;
            case 30: format = DXGI_FORMAT_R8G8_UNORM; break;
            case 53: format = DXGI_FORMAT_R32_UINT; break;
            case 55: format = DXGI_FORMAT_R32_FLOAT; break;
            case 65: format = DXGI_FORMAT_R16G16_FLOAT; break;
            case 70: format = DXGI_FORMAT_R8G8B8A8_UNORM; break;
            case 71: format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; break;
            case 80: format = DXGI_FORMAT_B8G8R8A8_UNORM; break;
            case 90: format = DXGI_FORMAT_R10G10B10A2_UNORM; break;
            case 92: format = DXGI_FORMAT_R11G11B10_FLOAT; break;
            case 105: format = DXGI_FORMAT_R32G32_FLOAT; break;
            case 115: format = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
            case 125: format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
            default: return false;
            }
            k.target_count = i + 1;
            k.mask |= word(152) & (15u << (4 * i));
            if (word(148) & (1u << i)) {
                uint64_t blend;
                std::memcpy(&blend, bytes + 160 + 8 * i, 8);
                if (blend >> 37) return false;
                k.color |= 1u << i;
                k.blends[i] = blend >> 3;
            }
        }
        switch (word(136)) {
        case 0: break;
        case 250: k.depth_format = DXGI_FORMAT_D16_UNORM; break;
        case 252: k.depth_format = DXGI_FORMAT_D32_FLOAT; break;
        case 255: k.depth_format = DXGI_FORMAT_D24_UNORM_S8_UINT; break;
        case 260: k.depth_format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT; break;
        default: return false;
        }
        for (unsigned i = 0; i < 16; ++i) {
            k.attributes[i] = word(224 + 4 * i);
            if (word(288 + 8 * i)) k.divisors[i] = word(292 + 8 * i);
        }
        // Dynamic on the source backend. These guesses never enter history
        // unless a live draw matches the complete state and DXIL signature.
        k.polygon = NVN_FRONT_FACE_CCW << 2;
        if (k.depth_format) {
            k.polygon |= NVN_FACE_BACK;
            k.depth_stencil = 1 | (NVN_DEPTH_FUNC_LEQUAL << 2);
        }
        return true;
    }

    std::vector<Recipe> profile_recipes(size_t limit)
    {
        std::vector<Recipe> result;
        const auto *dir = _wgetenv(L"DM_D3D12_PROFILE_DIR");
        if (!dir || !*dir) return result;
        std::set<std::pair<ShaderPair, GuestPipelineKey>> seen;
        bool have_graphics = false;
        for (bool fallback : {false, true}) {
            // A pairs table may be a Cartesian product of thousands of
            // programs. Prefer recorded draws and bound unobserved guesses.
            if (fallback) {
                if (have_graphics) break;
                limit = std::min(limit, result.size() + 256);
            }
            std::ifstream file(std::filesystem::path(dir) / (fallback ? "shader_pairs.tsv" : "pso_manifest.tsv"));
            std::string line;
            while (result.size() < limit && std::getline(file, line)) {
                std::istringstream row(line);
                std::string a, b;
                if (!(row >> a >> b) || a.starts_with('#')) continue;
                Recipe r;
                if (fallback) {
                    if (a.size() != 16 || b.size() != 16) continue;
                    std::memcpy(r.names.data(), a.data(), 16);
                    std::memcpy(r.names.data() + 16, b.data(), 16);
                    r.key.topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    r.key.target_count = 1;
                    r.key.target_formats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                    r.key.mask = 15;
                    r.key.polygon = NVN_FRONT_FACE_CCW << 2;
                } else if (a == "C" && b.size() == 18 && b.ends_with("_b")) {
                    std::memcpy(r.names.data(), b.data(), 16);
                } else if (a != "R" || !manifest_state(b, r)) continue;
                const std::string_view names(r.names.data(), r.names[16] ? 32 : 16);
                if (names.find_first_not_of("0123456789abcdef") != names.npos) continue;
                if (r.names[16]) have_graphics = true;
                auto add = [&] {
                    if (result.size() < limit && seen.emplace(r.names, r.key).second) result.push_back(r);
                };
                add();
                if (r.key.depth_format) {
                    r.key.depth_stencil |= 2; // depth write enabled
                    add();
                }
            }
        }
        return result;
    }

    // The driver library cannot enumerate its PSOs. Keep exact successful
    // descriptors separately from live observations, so guesses never affect
    // history ordering, prediction, or bias admission.
    void prepare_seeds()
    {
        const auto *version = std::getenv("DM_D3D12_SEED_VERSION");
        const std::string header = std::string("PSO1 ") + (version ? version : "") + "\n";
        auto path = path_;
        path += L".seeds-v1";
        std::ifstream input(path, std::ios::binary);
        std::string prefix(header.size(), '\0');
        std::unordered_set<uint64_t> seen;
        if (input.read(prefix.data(), prefix.size()) && prefix == header) {
            while (seen.size() <= max_recipes) {
                Recipe r;
                r.fields([&](auto &field) { input.read(reinterpret_cast<char *>(&field), sizeof(field)); });
                if (!input) break;
                // Only a completed pass ends in an empty record. Interrupted
                // passes retry the source tables using already stored native PSOs.
                if (!r.signature && !r.names.front() && input.peek() == EOF) {
                    std::printf("[timing] D3D12 seed index=%zu overlap=%zu\n", seen.size(), seen.size() - seeds_.size());
                    return;
                }
                if (!r.signature || !r.names.front() || r.key.target_count > 8 ||
                    r.key.depth_clamp > 1 || r.key.lower_left > 1 || r.key.point_geometry > 1) break;
                if (seen.insert(r.signature).second && !known_.contains(r.signature)) seeds_.push_back(r);
            }
        }
        input.close();
        seeds_ = profile_recipes(max_recipes);
        if (!seeds_.empty()) {
            seed_output_.open(path, std::ios::binary | std::ios::trunc);
            seed_output_.write(header.data(), header.size());
        }
    }

    void write_seed(Recipe r)
    {
        if (!seed_output_.is_open()) return;
        r.fields([&](const auto &field) {
            seed_output_.write(reinterpret_cast<const char *>(&field), sizeof(field));
        });
    }

    struct Memory {
        uint64_t working = 0, gpu = 0, budget = 0;
    };
    Memory memory() const
    {
        // The ARM64 MinGW sysroot may omit psapi.h. Use the Kernel32
        // PROCESS_MEMORY_COUNTERS ABI without an extra runtime dependency.
        struct Counters {
            DWORD size, faults;
            SIZE_T peak, working, quota[4], pagefile, peak_pagefile;
        } info{};
        static_assert(sizeof(Counters) == 72);
        using Query = BOOL (WINAPI *)(HANDLE, Counters *, DWORD);
        static const auto query = reinterpret_cast<Query>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo"));
        if (query) query(GetCurrentProcess(), &info, sizeof(info));
        DXGI_QUERY_VIDEO_MEMORY_INFO local{};
        if (adapter_) adapter_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
        return {info.working, local.CurrentUsage, local.Budget};
    }

    bool has_room()
    {
        if (limited_) return false;
        if (issued_ % 32) return true;
        MEMORYSTATUSEX physical{};
        physical.dwLength = sizeof(physical);
        const auto m = memory();
        if ((GlobalMemoryStatusEx(&physical) && physical.ullAvailPhys < (1024ull << 20)) ||
            (m.budget && m.gpu + (128ull << 20) > m.budget) || jobs_.size() >= max_jobs) {
            limited_ = true;
            std::printf("[timing] D3D12 warmup stopped, available=%llu MiB GPU=%llu/%llu MiB jobs=%zu\n",
                        physical.ullAvailPhys >> 20, m.gpu >> 20, m.budget >> 20, jobs_.size());
        }
        return !limited_;
    }

    void collect()
    {
        std::erase_if(pending_, [&](const auto &job) {
            if (!job->finished.load(std::memory_order_acquire)) return false;
            if (job->pipeline) {
                ++ready_;
                if (job->seed) write_seed({job->names, job->signature, job->key});
                else ++history_ready_;
                if (job->rebuilt && !job->consumed) {
                    ++warm_rebuilds_;
                    store(job->signature, job->pipeline.Get());
                    job->consumed = true;
                }
            }
            return true;
        });
    }

    void finish_warmup()
    {
        const auto done = issued_ - pending_.size();
        if (done == total_ && !limited_) write_seed({});
        if (seed_output_.is_open()) seed_output_.close();
        const auto m = memory();
        std::printf("[timing] D3D12 %s %s checked=%zu/%zu ready=%zu history_ready=%zu new=%u in %llu ms\n",
                    background_ ? "background" : "startup", limited_ ? "limited" :
                    done == total_ ? "complete" : "skipped", done, total_, ready_, history_ready_, warm_rebuilds_,
                    GetTickCount64() - start_);
        std::printf("[timing] D3D12 warmup working_set=%llu->%llu KiB delta=%lld KiB GPU=%llu->%llu KiB budget=%llu KiB\n",
                    before_.working >> 10, m.working >> 10, (int64_t(m.working) - int64_t(before_.working)) / 1024,
                    before_.gpu >> 10, m.gpu >> 10, m.budget >> 10);
        std::fflush(stdout);
        if (background_)
            std::printf("[timing] D3D12 background joined=%zu library_stores_including_live=%u\n",
                        joined_, stores_);
        background_ = false;
        pending_.clear();
        std::vector<Recipe>().swap(seeds_);
        next_save_ = std::chrono::steady_clock::now();
        checkpoint();
    }

    template<class Warm>
    void issue(Warm warm)
    {
        starting_ = true;
        issuing_seed_ = ahead_.empty();
        const auto *r = issuing_seed_ ? &seeds_[issued_ - history_] : ahead_.front();
        if (!issuing_seed_) ahead_.pop_front();
        // Live registration or a command scan may already have scheduled
        // this exact state between presents. Observe its completion once.
        auto existing = jobs_.find(r->signature);
        if (background_ && r->signature && existing != jobs_.end() &&
            existing->second->names == r->names && existing->second->key == r->key) {
            auto &job = existing->second;
            job->seed = issuing_seed_;
            pending_.push_back(job);
            ++joined_;
        } else warm(r);
        ++issued_;
        starting_ = false;
        issuing_seed_ = false;
    }

    template<class Warm>
    void startup(const GuestAccess &access, Warm warm)
    {
        start_ = GetTickCount64();
        before_ = memory();
        history_ = ahead_.size();
        if (mode_ != "history") prepare_seeds();
        total_ = history_ + seeds_.size();
        if (!total_) return;
        std::printf("[timing] D3D12 startup history=%zu profile=%zu\n", history_, seeds_.size());
        std::fflush(stdout);
        if (mode_ == "background") {
            background_ = true;
            return;
        }
        while (true) {
            collect();
            const auto done = issued_ - pending_.size();
            if (access.startup_progress && !access.startup_progress(done, total_, ready_)) break;
            if (done == total_) break;
            if (issued_ == total_ || pending_.size() >= 12) {
                Sleep(1);
                continue;
            }
            if (!has_room()) break;
            issue(warm);
            if (pending_.size() == 2) parallelize_scan();
        }
        finish_warmup();
    }

    // Guest shader lookup and root creation belong to the replay thread.
    // Bound its work to one recipe per present and leave PSO loads to workers.
    template<class Warm>
    void advance(Warm warm)
    {
        if (!background_) {
            if (!limited_) warm(nullptr);
            return;
        }
        collect();
        if (issued_ < total_ && pending_.size() < 4 && has_room()) issue(warm);
        if ((issued_ == total_ || limited_) && pending_.empty()) finish_warmup();
    }

    void checkpoint() noexcept
    {
        using namespace std::chrono;
        if (pending_output_) {
            output_.flush();
            pending_output_ = false;
        }
        if (warmed_ != reported_) {
            std::printf("[timing] D3D12 warmup served %u requests from %zu scheduled states\n", warmed_, jobs_.size());
            if (recompiled_ != reported_recompiled_) {
                std::printf("[timing] D3D12 warmup consumed %u recompiled states\n", recompiled_);
                reported_recompiled_ = recompiled_;
            }
            reported_ = warmed_;
        }
        if (save_.valid()) {
            if (save_.wait_for(seconds(0)) != std::future_status::ready) return;
            if (save_.get()) saved_ = scheduled_;
        }
        if (stores_ == saved_ || full_.load(std::memory_order_relaxed)) return;
        const auto now = steady_clock::now();
        if (now < next_save_) return;
        scheduled_ = stores_;
        next_save_ = now + seconds(5);
        try {
            save_ = std::async(std::launch::async, [this, hits = hits_, misses = misses_, stores = stores_] {
                return save(hits, misses, stores);
            });
        } catch (const std::exception &) {
            // Persistence is optional. A later checkpoint can retry.
        }
    }

private:
    ComPtr<IDXGIAdapter3> adapter_;
    Memory before_{};
    std::string mode_;
    ULONGLONG start_ = 0;
    size_t history_ = 0, total_ = 0, issued_ = 0, ready_ = 0, history_ready_ = 0, joined_ = 0;
    unsigned warm_rebuilds_ = 0;
    bool background_ = false, limited_ = false, issuing_seed_ = false;
    std::vector<Recipe> seeds_;
    std::ofstream seed_output_;
    bool starting_ = false;
    std::vector<std::shared_ptr<Job>> pending_;
    PipelineNotice notice_ = nullptr;

    bool save(unsigned hits, unsigned misses, unsigned stores) noexcept
    {
        try {
            const auto size = library_->GetSerializedSize();
            if (!size || size > max_size) {
                full_.store(size > max_size, std::memory_order_relaxed);
                return false;
            }
            std::vector<std::byte> data(size);
            // StorePipeline can grow the library between the size query and serialization.
            if (FAILED(library_->Serialize(data.data(), data.size()))) return false;
            auto pending = path_;
            pending += L".pending-" + std::to_wstring(GetCurrentProcessId());
            std::ofstream output(pending, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char *>(data.data()), data.size());
            output.close();
            if (!output || !MoveFileExW(pending.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
            std::printf("[timing] D3D12 pipeline library saved %zu bytes, %u hits, %u misses, %u new entries\n",
                        size, hits, misses, stores);
            std::fflush(stdout);
            return true;
        } catch (const std::exception &) {
            return false;
        }
    }

    static constexpr size_t max_size = 256u * 1024 * 1024;
    std::filesystem::path path_;
    std::vector<std::byte> data_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12PipelineLibrary> library_;
    unsigned hits_ = 0, misses_ = 0, stores_ = 0;
    unsigned saved_ = 0, scheduled_ = 0;
    std::atomic<bool> full_ = false;
    std::chrono::steady_clock::time_point next_save_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::future<bool> save_;
    // A full history must not consume every slot for command-list lookahead.
    // Live scans can discover new states even after the history stops growing.
    // Scale the retained recipe budget with physical RAM (one slot per MiB).
    const size_t max_recipes = [] {
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        return GlobalMemoryStatusEx(&memory) ?
            std::clamp<size_t>(memory.ullTotalPhys >> 20, 4096, 32768) : size_t(4096);
    }();
    const size_t max_jobs = max_recipes + 256;
    size_t history_records_ = 0;
    std::map<std::pair<ShaderPair, GuestPipelineKey>, unsigned> slope_variants_;
    std::multimap<ShaderPair, Recipe> recipes_;
    struct FragmentState {
        const Recipe *first = nullptr;
        bool conflict = false, multiple = false;
        unsigned predictions = 0;
    };
    // Keys point into the immutable recipe map.
    std::map<std::string_view, FragmentState> fragment_states_;
    std::set<ShaderPair> predicted_;
    const bool trace_jobs_ = std::getenv("DM_D3D12_HITCH_TIMING") != nullptr;
    const unsigned history_helpers_ = [] {
        const auto *value = std::getenv("DM_D3D12_HISTORY_HELPERS");
        if (!value) return 0u;
        return std::string_view(value) == "1" ? 1u : std::string_view(value) == "2" ? 2u : 0u;
    }();
    const bool lookahead_ = [] {
        const auto *mode = std::getenv("DM_D3D12_STARTUP_PIPELINES");
        const auto *value = std::getenv("DM_D3D12_PIPELINE_LOOKAHEAD");
        return (mode && (std::string_view(mode) == "full" || std::string_view(mode) == "history" ||
                         std::string_view(mode) == "background")) || (value && std::string_view(value) != "0");
    }();
    bool has_compute_history_ = false;
    const bool prefetch_compute_ = [] {
        const auto *value = std::getenv("DM_D3D12_PREFETCH_COMPUTE");
        return value && std::string_view(value) == "1";
    }();
    size_t speculative_compute_ = 0, speculative_code_bytes_ = 0;
    std::deque<const Recipe *> ahead_;
    std::unordered_set<uint64_t> known_;
    std::ofstream output_;
    bool pending_output_ = false;
    unsigned warmed_ = 0, reported_ = 0, recompiled_ = 0, reported_recompiled_ = 0;
    std::unordered_map<uint64_t, std::shared_ptr<Job>> jobs_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::thread worker_;
    std::array<std::thread, 4> helpers_;
};

// Fingerprints are scheduling hints only. A prepared upload still needs the
// same serial, descriptor and byte-for-byte snapshot as an unfiltered job.
class TextureUsage {
public:
    void open(std::filesystem::path path, bool small_blocks = false)
    {
        path += small_blocks ? L".block-use-v1" : L".astc-use-v1";
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (input) {
            const auto bytes = static_cast<std::streamoff>(input.tellg());
            if (bytes < 0 || bytes % sizeof(uint64_t) || bytes > std::streamoff(limit * sizeof(uint64_t))) return;
            count_ = size_t(bytes) / sizeof(uint64_t);
            input.seekg(0);
            for (size_t i = 0; i < size_t(bytes) / sizeof(uint64_t); ++i) {
                uint64_t key;
                if (!input.read(reinterpret_cast<char *>(&key), sizeof(key))) return;
                known_.insert(key);
            }
            input.close();
        }
        filter_ = !known_.empty();
        output_.open(path, std::ios::binary | std::ios::app);
        std::printf("[timing] %s usage loaded %zu fingerprints\n",
                    small_blocks ? "Small block texture" : "ASTC", known_.size());
    }

    bool filtering() const noexcept { return filter_; }

    bool select(const tex_t &object)
    {
        const auto &d = object.d;
        const auto size = object.L.size;
        const bool medium = uint64_t(d.width) * d.height >= (1u << 20);
        if (size < sizeof(uint64_t) || (!filter_ && !output_.is_open())) return medium;
        uint64_t hash = 14695981039346656037ull;
        const auto mix = [&](uint64_t word) { hash = (hash ^ word) * 1099511628211ull; };
        mix(d.format);
        mix(d.width);
        mix(d.height);
        mix(d.levels);
        mix(size);
        // Spread reads over the image so a shared border does not dominate.
        for (unsigned i = 0; i < 64; ++i) {
            uint64_t word;
            std::memcpy(&word, object.mem + (size - sizeof(word)) * i / 63, sizeof(word));
            mix(word);
        }
        const bool learned = known_.contains(hash);
        if (!learned && candidates_.size() < limit && output_.is_open())
            candidates_[object.serial] = hash;
        return filter_ ? learned : medium;
    }

    void forget(uint64_t serial) { candidates_.erase(serial); }

    void sampled(uint64_t serial)
    {
        if (candidates_.empty()) return;
        const auto entry = candidates_.extract(serial);
        if (entry.empty() || count_ >= limit || !known_.insert(entry.mapped()).second) return;
        output_.write(reinterpret_cast<const char *>(&entry.mapped()), sizeof(uint64_t));
        ++count_;
        dirty_ = true;
    }

    void checkpoint()
    {
        if (dirty_) output_.flush();
        dirty_ = false;
    }

private:
    static constexpr size_t limit = 8192;
    std::unordered_map<uint64_t, uint64_t> candidates_;
    std::unordered_set<uint64_t> known_;
    std::ofstream output_;
    size_t count_ = 0;
    bool filter_ = false, dirty_ = false;
};

struct GuestBinding {
    dmsh_vk_bind binding;
    const GraphicsShader *shader;
    int stage;
    const dmsh_vk_bind *combined = nullptr;
    UINT root = 0;
    bool read_only_storage = false;
    bool feedback_tiles = false;
    bool direct_guest = false;
};


// Index remapping must be invisible to the actual shader chosen by the
// pipeline, including linked variants. Reject system inputs such as VertexID.
static bool simple_inputs(std::span<const std::byte> code, bool vertex, bool instancing = false)
{
    if (code.size() < 32 || std::memcmp(code.data(), "DXBC", 4)) return false;
    const auto word = [&](size_t offset) {
        uint32_t value;
        std::memcpy(&value, code.data() + offset, sizeof(value));
        return value;
    };
    if (word(24) != code.size() || word(28) > (code.size() - 32) / 4) return false;
    for (size_t i = 0; i < word(28); ++i) {
        const size_t off = word(32 + i * 4);
        if (off > code.size() - 8) return false;
        if (std::memcmp(code.data() + off, "ISG1", 4)) continue;
        const size_t data = off + 8, bytes = word(off + 4);
        if (instancing) {
            if (bytes < 8 || bytes > code.size() - data || word(data + 4) != 8 ||
                word(data) > (bytes - 8) / 32) return false;
            for (size_t j = 0; j < word(data); ++j) {
                const auto semantic = word(data + 8 + j * 32 + 12);
                if (semantic != D3D_NAME_UNDEFINED && (vertex || semantic != D3D_NAME_POSITION))
                    return false;
            }
            return true;
        }
        if (!vertex) return bytes >= 8 && bytes <= code.size() - data && word(data) == 0;
        if (bytes < 40 || bytes > code.size() - data || word(data) != 1 || word(data + 4) != 8)
            return false;
        return word(data + 8 + 12) == D3D_NAME_UNDEFINED;
    }
    return false;
}

// DXIL's OSG1 signature identifies actual SV_Target slots, including gaps.
// Keep every attachment if the container or a semantic is unfamiliar.
unsigned pixel_targets(std::span<const std::byte> code)
{
    constexpr unsigned all = 0xff;
    if (code.size() < 32 || std::memcmp(code.data(), "DXBC", 4)) return all;
    const auto word = [&](size_t offset) {
        uint32_t value;
        std::memcpy(&value, code.data() + offset, sizeof(value));
        return value;
    };
    const auto parts = word(28);
    if (word(24) != code.size() || parts > (code.size() - 32) / 4) return all;
    for (size_t i = 0; i < parts; ++i) {
        const size_t offset = word(32 + i * 4);
        if (offset > code.size() - 8) return all;
        if (std::memcmp(code.data() + offset, "OSG1", 4)) continue;
        const size_t bytes = word(offset + 4), data = offset + 8;
        if (bytes < 8 || bytes > code.size() - data || word(data + 4) != 8) return all;
        const auto count = word(data);
        if (count > (bytes - 8) / 32) return all;
        unsigned slots = 0;
        for (size_t j = 0; j < count; ++j) {
            const auto row = data + 8 + j * 32;
            const auto semantic = word(row + 12);
            if (semantic == D3D_NAME_DEPTH || semantic == D3D_NAME_COVERAGE ||
                semantic == D3D_NAME_DEPTH_GREATER_EQUAL || semantic == D3D_NAME_DEPTH_LESS_EQUAL)
                continue;
            const auto index = word(row + 8);
            if (semantic != D3D_NAME_TARGET || index >= 8 || word(row + 20) != index) return all;
            slots |= 1u << index;
        }
        return slots;
    }
    return all;
}

// Each stage appends its views and samplers to separate contiguous heaps.
// The root signature fixes the offsets. Only the page bases change per draw.
struct GuestBindings {
    struct Table {
        UINT root, offset;
        bool samplers;
    };
    std::vector<GuestBinding> entries;
    std::vector<Table> tables;
    UINT views = 0, samplers = 0;
};

struct GuestProgram {
    GraphicsShader vertex, fragment, compute;
    ComPtr<ID3D12RootSignature> compute_root;
    ComPtr<ID3D12PipelineState> compute_pipeline;
    GuestBindings compute_bindings;
    unsigned color_slots = 0xff;
};

struct GuestPipeline {
    struct State {
        ComPtr<ID3D12PipelineState> normal, gather, visibility;
        bool consecutive_instances = false;
        ComPtr<ID3D12PipelineState> affine{};
        ComPtr<ID3D12PipelineState> unmarked{};
        UINT matrix_root = 0;
    };
    ComPtr<ID3D12RootSignature> root;
    std::map<GuestPipelineKey, State> pipelines;
    GuestBindings bindings;
    UINT resource_roots = 0;
};


enum class BindingType { cbv, srv, uav, sampler };
constexpr unsigned physical_store_register_space = 2;
constexpr uint64_t physical_store_bytes = 1024 * 1024;

bool has_physical_stores(const GraphicsShader &shader)
{
    return std::ranges::any_of(shader.bindings, [](const auto &binding) {
        return binding.kind == DMSH_VK_KIND_GMEM_MAP;
    });
}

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

bool astc_format(int format)
{
    return format >= NVN_FORMAT_RGBA_ASTC_4x4 && format <= NVN_FORMAT_RGBA_ASTC_12x12_SRGB;
}

DXGI_FORMAT component_format(unsigned format);

// Vulkan uses the same typed image formats for the integer-to-float
// attribute aliases. RGBX storage shares the four-channel layout.
int texture_storage_format(int format)
{
    if (format >= NVN_FORMAT_RGBX8 && format <= NVN_FORMAT_RGBX32I)
        return NVN_FORMAT_RGBA8 + (format - NVN_FORMAT_RGBX8);
    if (format >= NVN_FORMAT_R8_UI2F && format <= NVN_FORMAT_RGBA32_I2F) {
        constexpr int formats[] = {
            NVN_FORMAT_R8UI, NVN_FORMAT_R8I, NVN_FORMAT_R16UI, NVN_FORMAT_R16I, NVN_FORMAT_R32UI, NVN_FORMAT_R32I,
            NVN_FORMAT_RG8UI, NVN_FORMAT_RG8I, NVN_FORMAT_RG16UI, NVN_FORMAT_RG16I, NVN_FORMAT_RG32UI, NVN_FORMAT_RG32I,
            NVN_FORMAT_RGB8UI, NVN_FORMAT_RGB8I, NVN_FORMAT_RGB16UI, NVN_FORMAT_RGB16I, NVN_FORMAT_RGB32UI, NVN_FORMAT_RGB32I,
            NVN_FORMAT_RGBA8UI, NVN_FORMAT_RGBA8I, NVN_FORMAT_RGBA16UI, NVN_FORMAT_RGBA16I, NVN_FORMAT_RGBA32UI, NVN_FORMAT_RGBA32I};
        static_assert(std::size(formats) == NVN_FORMAT_RGBA32_I2F - NVN_FORMAT_R8_UI2F + 1);
        return formats[format - NVN_FORMAT_R8_UI2F];
    }
    switch (format) {
    case NVN_FORMAT_RGB10A2_UI2F: return NVN_FORMAT_RGB10A2UI;
    case NVN_FORMAT_RGB10A2_I2F: return NVN_FORMAT_RGB10A2I;
    case NVN_FORMAT_RGBX8_SRGB: return NVN_FORMAT_RGBA8_SRGB;
    case NVN_FORMAT_BGRX8: return NVN_FORMAT_BGRA8;
    case NVN_FORMAT_BGRX8_SRGB: return NVN_FORMAT_BGRA8_SRGB;
    default: return format;
    }
}

bool expanded_texture(int format)
{
    return (format >= NVN_FORMAT_RGB8 && format <= NVN_FORMAT_RGB32I) ||
           format == NVN_FORMAT_RGB10A2SN || format == NVN_FORMAT_RGB10A2I;
}

// D3D12 lacks signed 10:10:10:2 textures and portable three-channel
// integer/float images. Keep the NVN pitch in guest memory. Only widen
// the D3D12 copy, including on subsequent linear texture refreshes.
void expand_texture_row(int format, void *destination, const void *source, unsigned width)
{
    auto *dst = static_cast<uint8_t *>(destination);
    auto *src = static_cast<const uint8_t *>(source);
    if (format >= NVN_FORMAT_RGB8 && format <= NVN_FORMAT_RGB32I) {
        const unsigned size = nvn_fmt_bpb(format, nullptr, nullptr) / 3;
        for (unsigned x = 0; x < width; ++x) {
            std::memcpy(dst, src, 3 * size);
            std::memset(dst + 3 * size, 0, size); // SRV supplies alpha one.
            dst += 4 * size;
            src += 3 * size;
        }
        return;
    }
    for (unsigned x = 0; x < width; ++x) {
        uint32_t word;
        std::memcpy(&word, src + 4 * x, 4);
        int16_t values[4];
        for (int c = 0; c < 4; ++c) {
            const int sign = c == 3 ? 2 : 512;
            const int bits = int((word >> (10 * c)) & (2 * sign - 1));
            const int value = (bits ^ sign) - sign;
            values[c] = format == NVN_FORMAT_RGB10A2I ? value : value == -sign ? INT16_MIN :
                int(std::round(value * 32767.0 / (sign - 1)));
        }
        std::memcpy(dst + 8 * x, values, 8);
    }
}

void pack_texture_row(int format, void *destination, const void *source, unsigned width)
{
    auto *dst = static_cast<uint8_t *>(destination);
    auto *src = static_cast<const uint8_t *>(source);
    if (format >= NVN_FORMAT_RGB8 && format <= NVN_FORMAT_RGB32I) {
        const unsigned size = nvn_fmt_bpb(format, nullptr, nullptr) / 3;
        for (unsigned x = 0; x < width; ++x)
            std::memcpy(dst + x * 3 * size, src + x * 4 * size, 3 * size);
        return;
    }
    for (unsigned x = 0; x < width; ++x) {
        uint32_t word = 0;
        int16_t values[4];
        std::memcpy(values, src + 8 * x, 8);
        for (int c = 0; c < 4; ++c) {
            const int sign = c == 3 ? 2 : 512;
            const int value = format == NVN_FORMAT_RGB10A2I ? values[c] : values[c] == INT16_MIN ? -sign :
                int(std::round(values[c] * (sign - 1) / 32767.0));
            word |= (uint32_t(value) & (2 * sign - 1)) << (10 * c);
        }
        std::memcpy(dst + 4 * x, &word, 4);
    }
}

DXGI_FORMAT texture_format(int format)
{
    if (astc_format(format)) {
#ifdef NVN_D3D12_ASTC
        return format >= NVN_FORMAT_RGBA_ASTC_4x4_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
#else
        throw std::runtime_error("NVN ASTC sampling requires a host built with -AstcEncoderSource");
#endif
    }
    format = texture_storage_format(format);
    switch (format) {
    case NVN_FORMAT_STENCIL8: return DXGI_FORMAT_R8_UINT;
    case NVN_FORMAT_DEPTH16: return DXGI_FORMAT_R16_UNORM;
    case NVN_FORMAT_DEPTH32F: return DXGI_FORMAT_R32_FLOAT;
    case NVN_FORMAT_RGB8: case NVN_FORMAT_RGB8SN: case NVN_FORMAT_RGB8UI: case NVN_FORMAT_RGB8I:
    case NVN_FORMAT_RGB16F: case NVN_FORMAT_RGB16: case NVN_FORMAT_RGB16SN: case NVN_FORMAT_RGB16UI:
    case NVN_FORMAT_RGB16I: case NVN_FORMAT_RGB32F: case NVN_FORMAT_RGB32UI: case NVN_FORMAT_RGB32I:
        return component_format(NVN_FORMAT_RGBA8 + format - NVN_FORMAT_RGB8);
    case NVN_FORMAT_RGB10A2SN: return DXGI_FORMAT_R16G16B16A16_SNORM;
    case NVN_FORMAT_RGB10A2I: return DXGI_FORMAT_R16G16B16A16_SINT;
    case NVN_FORMAT_RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case NVN_FORMAT_BGRA8: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case NVN_FORMAT_BGRA8_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case NVN_FORMAT_RGBA4: return DXGI_FORMAT_B4G4R4A4_UNORM;
    case NVN_FORMAT_RGB5:
    case NVN_FORMAT_RGB5A1:
    case NVN_FORMAT_BGR5A1: return DXGI_FORMAT_B5G5R5A1_UNORM;
    case NVN_FORMAT_BGR565:
    case NVN_FORMAT_RGB565: return DXGI_FORMAT_B5G6R5_UNORM;
    case NVN_FORMAT_RGB9E5F: return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
    case NVN_FORMAT_R11G11B10F: return DXGI_FORMAT_R11G11B10_FLOAT;
    case NVN_FORMAT_RGB_DXT1:
    case NVN_FORMAT_RGBA_DXT1: return DXGI_FORMAT_BC1_UNORM;
    case NVN_FORMAT_RGB_DXT1_SRGB:
    case NVN_FORMAT_RGBA_DXT1_SRGB: return DXGI_FORMAT_BC1_UNORM_SRGB;
    case NVN_FORMAT_RGBA_DXT3: return DXGI_FORMAT_BC2_UNORM;
    case NVN_FORMAT_RGBA_DXT3_SRGB: return DXGI_FORMAT_BC2_UNORM_SRGB;
    case NVN_FORMAT_RGBA_DXT5: return DXGI_FORMAT_BC3_UNORM;
    case NVN_FORMAT_RGBA_DXT5_SRGB: return DXGI_FORMAT_BC3_UNORM_SRGB;
    case NVN_FORMAT_RGTC1_UNORM: return DXGI_FORMAT_BC4_UNORM;
    case NVN_FORMAT_RGTC1_SNORM: return DXGI_FORMAT_BC4_SNORM;
    case NVN_FORMAT_RGTC2_UNORM: return DXGI_FORMAT_BC5_UNORM;
    case NVN_FORMAT_RGTC2_SNORM: return DXGI_FORMAT_BC5_SNORM;
    case NVN_FORMAT_BPTC_UNORM: return DXGI_FORMAT_BC7_UNORM;
    case NVN_FORMAT_BPTC_UNORM_SRGB: return DXGI_FORMAT_BC7_UNORM_SRGB;
    case NVN_FORMAT_BPTC_SFLOAT: return DXGI_FORMAT_BC6H_SF16;
    case NVN_FORMAT_BPTC_UFLOAT: return DXGI_FORMAT_BC6H_UF16;
    default:
        if (const auto dxgi = component_format(format); dxgi != DXGI_FORMAT_UNKNOWN) return dxgi;
        throw std::invalid_argument("Unsupported NVN texture format " + std::to_string(format));
    }
}

bool color_target_format(int format)
{
    format = texture_storage_format(format);
    return !expanded_texture(format) && (format == NVN_FORMAT_RGBA8_SRGB || format == NVN_FORMAT_BGRA8 ||
        format == NVN_FORMAT_BGRA8_SRGB || format == NVN_FORMAT_R11G11B10F ||
        component_format(format) != DXGI_FORMAT_UNKNOWN);
}

struct DepthFormat {
    DXGI_FORMAT resource, target, sampled;
    bool stencil;
};

// Multiple live NVN texture objects can describe the same depth storage.
// Require identical backing and layout. An unbacked test texture is private.
struct DepthStorage {
    uintptr_t address;
    uint64_t size, private_serial;
    int format, flags, samples, block_height;
    uint32_t width, height, depth, levels, stride;
    uint8_t has_layout;
    std::array<uint8_t, 8> layout;
    auto operator<=>(const DepthStorage &) const = default;
};

struct DepthTarget : ColorTarget {
    size_t references = 0;
    DepthFormat layout{};

    D3D12_CPU_DESCRIPTOR_HANDLE read_only_view(unsigned slice, unsigned level) const
    {
        return view(slice, true, level);
    }
};

constexpr auto sampled_depth_read = D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;

DepthFormat depth_format(int format)
{
    switch (format) {
    case NVN_FORMAT_DEPTH16:
        return {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM, false};
    case NVN_FORMAT_DEPTH24:
    case NVN_FORMAT_DEPTH24_STENCIL8:
        return {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT,
                DXGI_FORMAT_R24_UNORM_X8_TYPELESS, format == NVN_FORMAT_DEPTH24_STENCIL8};
    case NVN_FORMAT_DEPTH32F:
        return {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT, false};
    case NVN_FORMAT_DEPTH32F_STENCIL8:
        return {DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_D32_FLOAT_S8X24_UINT,
                DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, true};
    default: return {};
    }
}

DXGI_FORMAT component_format(unsigned format)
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
    case NVN_FORMAT_R16: return DXGI_FORMAT_R16_UNORM;
    case NVN_FORMAT_R16SN: return DXGI_FORMAT_R16_SNORM;
    case NVN_FORMAT_R16UI: return DXGI_FORMAT_R16_UINT;
    case NVN_FORMAT_R16I: return DXGI_FORMAT_R16_SINT;
    case NVN_FORMAT_RG16F: return DXGI_FORMAT_R16G16_FLOAT;
    case NVN_FORMAT_RG16: return DXGI_FORMAT_R16G16_UNORM;
    case NVN_FORMAT_RG16SN: return DXGI_FORMAT_R16G16_SNORM;
    case NVN_FORMAT_RG16UI: return DXGI_FORMAT_R16G16_UINT;
    case NVN_FORMAT_RG16I: return DXGI_FORMAT_R16G16_SINT;
    case NVN_FORMAT_RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case NVN_FORMAT_RGBA16: return DXGI_FORMAT_R16G16B16A16_UNORM;
    case NVN_FORMAT_RGBA16SN: return DXGI_FORMAT_R16G16B16A16_SNORM;
    case NVN_FORMAT_RGBA16UI: return DXGI_FORMAT_R16G16B16A16_UINT;
    case NVN_FORMAT_RGBA16I: return DXGI_FORMAT_R16G16B16A16_SINT;
    case NVN_FORMAT_R8: return DXGI_FORMAT_R8_UNORM;
    case NVN_FORMAT_R8SN: return DXGI_FORMAT_R8_SNORM;
    case NVN_FORMAT_R8UI: return DXGI_FORMAT_R8_UINT;
    case NVN_FORMAT_R8I: return DXGI_FORMAT_R8_SINT;
    case NVN_FORMAT_RG8: return DXGI_FORMAT_R8G8_UNORM;
    case NVN_FORMAT_RG8SN: return DXGI_FORMAT_R8G8_SNORM;
    case NVN_FORMAT_RG8UI: return DXGI_FORMAT_R8G8_UINT;
    case NVN_FORMAT_RG8I: return DXGI_FORMAT_R8G8_SINT;
    case NVN_FORMAT_RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case NVN_FORMAT_RGBA8SN: return DXGI_FORMAT_R8G8B8A8_SNORM;
    case NVN_FORMAT_RGBA8UI: return DXGI_FORMAT_R8G8B8A8_UINT;
    case NVN_FORMAT_RGBA8I: return DXGI_FORMAT_R8G8B8A8_SINT;
    case NVN_FORMAT_RGB10A2: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case NVN_FORMAT_RGB10A2UI: return DXGI_FORMAT_R10G10B10A2_UINT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

DXGI_FORMAT vertex_format(unsigned format)
{
    const auto dxgi = component_format(format);
    if (dxgi == DXGI_FORMAT_UNKNOWN)
        throw std::runtime_error("Unsupported NVN vertex format " + std::to_string(format));
    return dxgi;
}

bool expand_vertex_float4(unsigned format)
{
    return format == NVN_FORMAT_RGB10A2SN || format == NVN_FORMAT_RGBA8_I2F || format == NVN_FORMAT_RGBA8_UI2F;
}

// NVN can place a color at byte 14 after a float3 and an RG8. D3D12
// requires element offsets aligned to the format size, up to four bytes.
// Reuse the dedicated slots for attributes that need CPU conversion.
bool separate_vertex_stream(va_st attribute)
{
    if (expand_vertex_float4(attribute.fmt)) return true;
    if (!(attribute.offset & 3)) return false;
    const auto bytes = nvn_fmt_bpb(attribute.fmt, nullptr, nullptr);
    return bytes > 1 && attribute.offset % std::min(bytes, 4) != 0;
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

// D3D12's separate ALPHA_FACTOR is optional. When RGB does not also
// consume constant color, all targets can share a replicated alpha.
bool replicate_blend_alpha(const GuestPipelineKey &key)
{
    bool needed = false;
    for (unsigned i = 0; i < key.target_count; ++i) {
        if (!(key.color & (1u << i))) continue;
        const auto blend = std::bit_cast<blend_st>(key.blends[i] << 3);
        for (unsigned factor : {unsigned(blend.src_rgb), unsigned(blend.dst_rgb)}) {
            if (factor == NVN_BLEND_FUNC_CONSTANT_COLOR || factor == NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_COLOR)
                return false;
            if (factor == NVN_BLEND_FUNC_CONSTANT_ALPHA || factor == NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_ALPHA)
                needed = true;
        }
    }
    return needed;
}

D3D12_BLEND blend_factor(unsigned factor, bool alpha, bool replicated = false)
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
    case NVN_BLEND_FUNC_CONSTANT_COLOR: return D3D12_BLEND_BLEND_FACTOR;
    case NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_COLOR: return D3D12_BLEND_INV_BLEND_FACTOR;
    case NVN_BLEND_FUNC_CONSTANT_ALPHA:
        return alpha || replicated ? D3D12_BLEND_BLEND_FACTOR : D3D12_BLEND_ALPHA_FACTOR;
    case NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_ALPHA:
        return alpha || replicated ? D3D12_BLEND_INV_BLEND_FACTOR : D3D12_BLEND_INV_ALPHA_FACTOR;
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

// Keep current-frame color on the graphics queue. The worker owns a slot
// between the readback fence and publication of the 2x detail prediction.
// Recycle uploads only after the last consuming GPU submission completes.
class HexagonPipeline {
public:
    enum class Stage { free, recording, queued, processing, ready, sampling, retiring };
    struct Slot {
        ColorTarget luma;
        ComPtr<ID3D12Resource> upload, output;
        Stage stage = Stage::free;
        uint64_t frame = 0, fence = 0;
        int width = 0, height = 0, x = 0, y = 0;
        bool scene = false, uploaded = false;
        double rpc_ms = 0;
    };
    Slot *recording = nullptr, *sample = nullptr;

    explicit HexagonPipeline(ID3D12Fence *fence) : fence_(fence), worker_([this] { loop(); }) {}
    ~HexagonPipeline() {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_one();
        worker_.join();
    }

    void select(uint64_t frame, const NVNcopyRegion &sr, bool scene) {
        const auto completed = fence_->GetCompletedValue();
        const std::lock_guard lock(mutex_);
        if (failed_) return;
        for (auto &s : slots_) {
            if (s.stage == Stage::retiring && !s.uploaded && s.fence <= completed) s.stage = Stage::free;
            if (s.stage == Stage::ready) {
                if (s.frame >= frame || frame - s.frame > 2 || s.width != sr.width || s.height != sr.height ||
                    s.x != sr.xoffset || s.y != sr.yoffset || s.scene != scene) {
                    s.stage = Stage::free;
                } else if (!sample || s.frame > sample->frame) {
                    if (sample) sample->stage = Stage::free;
                    sample = &s;
                } else {
                    s.stage = Stage::free;
                }
            }
        }
        // A prediction consumed at age one can cover a late next request.
        // Both draws only read it on the same queue. Keep the most recent
        // sampling fence until the slot can be overwritten.
        for (auto &s : slots_) {
            if (s.stage != Stage::retiring || !s.uploaded) continue;
            if (!sample && frame > s.frame && frame - s.frame <= 2 &&
                s.width == sr.width && s.height == sr.height &&
                s.x == sr.xoffset && s.y == sr.yoffset && s.scene == scene) {
                sample = &s;
            } else if (s.fence <= completed) {
                s.stage = Stage::free;
            }
        }
        if (sample) sample->stage = Stage::sampling;
        for (auto &s : slots_) {
            if (s.stage != Stage::free) continue;
            s.stage = Stage::recording;
            s.frame = frame;
            s.width = sr.width;
            s.height = sr.height;
            s.x = sr.xoffset;
            s.y = sr.yoffset;
            s.scene = scene;
            s.uploaded = false;
            recording = &s;
            break;
        }
        if (stats_) {
            ++attempts_;
            if (!recording) ++skipped_;
            if (sample) {
                ++hits_;
                if (sample->uploaded) ++reused_;
                if (frame - sample->frame == 2) ++older_;
                rpc_ms_ += sample->rpc_ms;
            }
            if (attempts_ % 120 == 0)
                std::fprintf(stderr, "[hvx] frame %llu attempts %u composed %u age2 %u skipped %u reused %u mean RPC %.3f ms\n",
                             static_cast<unsigned long long>(frame), attempts_, hits_, older_, skipped_, reused_,
                             rpc_ms_ / std::max(1u, hits_));
        }
    }

    void submitted(uint64_t value) {
        if (!recording && !sample) return;
        const std::lock_guard lock(mutex_);
        if (sample) {
            sample->uploaded = true;
            sample->fence = value;
            sample->stage = Stage::retiring;
            sample = nullptr;
        }
        if (recording) {
            recording->fence = value;
            recording->stage = Stage::queued;
            recording = nullptr;
            cv_.notify_one();
        }
    }

    void cancel() {
        const std::lock_guard lock(mutex_);
        if (recording) {
            recording->luma = ColorTarget{};
            recording->stage = Stage::free;
            recording = nullptr;
        }
        if (sample) {
            sample->stage = sample->uploaded ? Stage::retiring : Stage::free;
            sample = nullptr;
        }
    }

private:
    Slot *next() {
        Slot *job = nullptr;
        for (auto &s : slots_) {
            if (s.stage != Stage::queued) continue;
            if (!job || job->frame < s.frame) job = &s;
        }
        return job;
    }

    bool process(Slot &s) {
        if (FAILED(fence_->SetEventOnCompletion(s.fence, nullptr)) ||
            fence_->GetCompletedValue() == UINT64_MAX) return false;
        const UINT pitch = (UINT(s.width) + 255) & ~255u;
        const D3D12_RANGE read{0, SIZE_T(pitch) * s.height}, empty{0, 0};
        void *input = nullptr, *output = nullptr;
        const auto start = std::chrono::steady_clock::now();
        if (FAILED(s.luma.readback->Map(0, &read, &input))) return false;
        const HRESULT mapped = s.upload->Map(0, &empty, &output);
        const bool ok = SUCCEEDED(mapped) && session_.run(input, output, pitch, s.height);
        s.luma.readback->Unmap(0, &empty);
        if (SUCCEEDED(mapped)) s.upload->Unmap(0, ok ? nullptr : &empty);
        s.rpc_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return ok;
    }

    void loop() {
        std::unique_lock lock(mutex_);
        for (;;) {
            cv_.wait(lock, [this] { return stopping_ || next(); });
            if (stopping_) return;
            auto &job = *next();
            job.stage = Stage::processing;
            for (auto &s : slots_) {
                if (s.stage == Stage::queued) s.stage = Stage::retiring;
            }
            lock.unlock();
            bool ok = false;
            try {
                ok = process(job);
            } catch (const std::exception &e) {
                std::fprintf(stderr, "[RED] Hexagon worker: %s\n", e.what());
            }
            lock.lock();
            if (!ok) {
                failed_ = true;
                std::fprintf(stderr, "[RED] Hexagon worker unavailable, using FSR 1\n");
                return;
            }
            job.stage = Stage::ready;
        }
    }

    ComPtr<ID3D12Fence> fence_;
    HexagonSession session_;
    std::array<Slot, 4> slots_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false, failed_ = false;
    const bool stats_ = std::getenv("DM_HEXAGON_STATS") != nullptr;
    unsigned attempts_ = 0, hits_ = 0, older_ = 0, skipped_ = 0, reused_ = 0;
    double rpc_ms_ = 0;
    std::thread worker_;
};

class Replay::Device {
public:
    Device();
    ~Device()
    {
        list_.drain();
        try {
            drain();
        } catch (const std::exception &error) {
            std::fprintf(stderr, "[RED] Cannot finish D3D12 submission: %s\n", error.what());
        }
        if (present_worker_.joinable()) {
            {
                const std::lock_guard lock(present_mutex_);
                stop_present_ = true;
            }
            present_cv_.notify_one();
            present_worker_.join();
        }
        if (prefetch_worker_.joinable()) {
            {
                const std::lock_guard lock(prefetch_lock_);
                stopping_ = true;
            }
            prefetch_ready_.notify_one();
            prefetch_worker_.join();
        }
        complete_present_copy();
    }
    void add_buffer(std::span<std::byte> memory);
    void add_compute_program(const void *program, std::span<const std::byte> dxil);
    void add_color_target(uint64_t serial, uint32_t width, uint32_t height, std::span<std::byte> rgba,
                          int format = NVN_FORMAT_RGBA8, uint32_t depth = 0, uint32_t layers = 1,
                          uint16_t levels = 1);
    void flush_cpu_texture(uint64_t serial)
    {
        // Preserve the CPU shadow across explicit flushes. A fresh scan on
        // the next bind skips identical uploads and narrows changed rows.
        const auto it = textures_.find(serial);
        if (it != textures_.end() && !it->second.linear_shadow.empty() &&
            !it->second.gpu_written && !targets_.contains(serial)) {
            ++sampled_binding_epoch_;
            it->second.linear_checked = false;
            it->second.linear_ticket = 0;
            return;
        }
        remove_color_target(serial);
    }
    void remove_color_target(uint64_t serial)
    {
        ++sampled_binding_epoch_;
        const auto start = timing_.now();
        const auto retire = [&](auto node, auto &pool) {
            if (node.empty() || !usable_ || segment_open_) return;
            auto &target = node.mapped();
            const auto bytes = target.recycle_bytes;
            if (!bytes || target.readback) return;
            if (target.volume || target.slices > 1) {
                if (bytes > layer_budget - layer_bytes_ || idle_layers_.size() >= 64) return;
                target.retired_at = pool_epoch_;
                layer_expiry_ = std::min(layer_expiry_, pool_epoch_ + layer_lifetime);
                idle_layers_.emplace(LayerShape{target.width(0), target.height(0), target.format,
                                               target.mips, target.slices, target.volume}, std::move(target));
                layer_bytes_ += bytes;
                timing_.peak_target_pool = std::max(timing_.peak_target_pool, available_target_bytes_ + layer_bytes_);
                return;
            }
            if (!reserve_target_space(bytes)) return;
            target.retired_at = pool_epoch_;
            if (retain_targets_)
                next_target_expiry_ = std::min(next_target_expiry_, pool_epoch_ + target_lifetime_);
            pool.emplace(TargetShape{target.width(0), target.height(0), target.format, target.mips},
                         std::move(target));
            available_target_bytes_ += bytes;
            timing_.peak_target_pool = std::max(timing_.peak_target_pool, available_target_bytes_ + layer_bytes_);
        };
        retire(targets_.extract(serial), available_color_targets_);
        retire(release_depth(serial), available_depth_targets_);
        if (auto removed = prepared_textures_.extract(serial); !removed.empty()) {
            retire_prefetch(removed.mapped());
            refill_pending_ = true;
        }
        forget_deferred(serial);
        if (texture_usage_) texture_usage_->forget(serial);
        if (block_usage_) block_usage_->forget(serial);
        if (auto texture = textures_.find(serial); texture != textures_.end()) {
            if (texture->second.handle) texture_handles_.erase(texture->second.handle);
            if (serial && serial == snapshot_serial_) {
                snapshot_serial_ = 0;
                if (usable_ && !segment_open_ && texture->second.ready && !texture->second.handle) {
                    retired_bc_ = std::move(texture->second);
                    if (timing_.trace_hitches)
                        std::printf("[timing] Frame %llu retired BC image %llu\n",
                                    (unsigned long long)presented_frames_ + 1, (unsigned long long)serial);
                }
            }
            textures_.erase(texture);
        }
        ++timing_.releases;
        timing_.release_cost += timing_.now() - start;
    }
    bool has_color_target(uint64_t serial) const { return targets_.contains(serial); }
    void prefetch_texture(const tex_t &object);
    void add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width, uint32_t height,
                     uint16_t levels = 1, uint32_t depth = 0, uint32_t layers = 1);
    void add_graphics_program(const void *program, std::span<const std::byte> vertex,
                              std::span<const std::byte> fragment, bool textured);
    void set_guest_access(GuestAccess access)
    {
        guest_access_ = access;
        if (pipeline_library_) pipeline_library_->set_pipeline_notice(access.pipeline_creation);
        // Full mode runs before guest initialization. Legacy mode "1" only
        // schedules an initial batch and leaves the remainder to presents.
        if (!pipeline_library_ || !access.history_shader || startup_scheduled_) return;
        startup_scheduled_ = true;
        const auto *mode = std::getenv("DM_D3D12_STARTUP_PIPELINES");
        const auto *warmup = std::getenv("DM_D3D12_PIPELINE_WARMUP");
        if (warmup && std::string_view(warmup) == "0") return;
        if (mode && (std::string_view(mode) == "full" || std::string_view(mode) == "history" ||
                     std::string_view(mode) == "background")) {
            pipeline_library_->startup(access, [this](const auto *recipe) { warm_next_recipe(recipe); });
        } else if (mode && std::string_view(mode) == "1")
            for (unsigned i = 0; i < 16; ++i) warm_next_recipe();
    }
    void prepare_compute(GuestProgram &program);
    void add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment, GraphicsShader compute)
    {
        auto &program = guest_programs_.insert_or_assign(serial, GuestProgram{vertex, fragment, compute, {}, {}, {}}).first->second;
        program.color_slots = pixel_targets(fragment.code);
        if (timing_.trace_hitches && !compute.code.empty())
            std::printf("[timing] Frame %llu registered compute %.*s\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        int(compute.name.size()), compute.name.empty() ? "" : compute.name.data());
        if (pipeline_library_ && !compute.code.empty()) {
            try {
                const bool speculative = pipeline_library_->warm_compute(compute, [&] {
                    prepare_compute(program);
                    return program.compute_root;
                });
                if (speculative && timing_.trace_hitches)
                    std::printf("[timing] Frame %llu queued unobserved compute %.*s\n",
                                static_cast<unsigned long long>(presented_frames_ + 1),
                                int(compute.name.size()), compute.name.data());
            } catch (const std::exception &) {
                // Dispatch can retry with the live shader and report any error.
            }
        }
        if (pipeline_library_ && !vertex.code.empty() && !fragment.code.empty())
            warm_graphics(serial, program);
    }
    void remove_guest_graphics(uint64_t serial)
    {
        if (!guest_programs_.erase(serial)) return;
        std::erase_if(guest_pipelines_, [serial](const auto &entry) {
            return std::get<0>(entry.first) == serial || std::get<1>(entry.first) == serial;
        });
    }
    void submit(std::span<const std::span<const std::byte>> records, bool lower_left,
                uintptr_t queue, size_t &list_index, bool near_minus_w);
    uint64_t pending_fence(uintptr_t queue) const {
        return queue && queue == pending_game_queue_ ? pending_game_fence_ : 0;
    }
    FenceWait wait_fence(uint64_t fence, uint64_t timeout_ns);
    void drain()
    {
        finish_present();
        if (pending_game_fence_) wait_fence(pending_game_fence_, UINT64_MAX);
    }
    void forget_queue(uintptr_t queue) { queues_.erase(queue); }
    void attach_window(HWND hwnd, uint32_t width, uint32_t height);
    void detach_window()
    {
        drain();
        if (SUCCEEDED(complete_present_copy())) {
            present_copies_ = {};
            spatial_intermediate_ = {};
            lsfg_.chain.reset();
            swap_.Reset();
        }
    }
    PresentInfo present(uint64_t serial, unsigned interval, bool lower_left, PresentCrop crop);
    const char *fsr3_unavailable() const noexcept
    {
#ifdef NVN_D3D12_FSR3
        return fsr3_missing_capability(device_.Get());
#else
        return "this host was built without the FSR 3.1 DXIL passes";
#endif
    }
    std::vector<std::byte> read_color_target(uint64_t serial);

private:
    ComPtr<ID3D12Resource> buffer(uint64_t size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state,
                                  D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE);
    Buffer &resolve(uint64_t address, uint64_t size, uint64_t &offset);
    Buffer &shader_storage(uint64_t address, uint64_t size, uint64_t prefix, uint64_t &offset,
                           Buffer *producer = nullptr, uint64_t source_offset = 0);
    void prepare_storage_ranges(const std::vector<GuestBinding> &bindings, const ReplayState &state);
    Buffer initialized_uav(uint64_t size, std::span<const std::byte> data);
    void bind_raw_uav(Buffer *storage, uint64_t offset, uint64_t bytes, D3D12_CPU_DESCRIPTOR_HANDLE handle);
    void begin_physical_stores();
    void commit_physical_stores();
    void transition(Buffer &buffer, D3D12_RESOURCE_STATES state);
    void transition(ColorTarget &target, D3D12_RESOURCE_STATES state);
    void clear_recycled_color(ColorTarget &target);
    void clear_depth_target(DepthTarget &target);
    bool place_target(ColorTarget &target, const D3D12_RESOURCE_DESC &desc);
    void finish_attachment_states(bool submitted);
    void transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
    void begin(bool presenting = false);
    void execute(bool game_segment = false, bool defer_present = false, bool defer_game = false);
    void release_unused_pools();
    HRESULT complete_present_copy() noexcept;
    void submit_prefix();
    void decay_buffers();
    void pack_hexagon(HexagonPipeline::Slot &, ColorTarget &, const NVNcopyRegion &);
    bool hexagon_resolve(ColorTarget &source, const NVNcopyRegion &sr, bool scene);
    void start_gpu_timing();
    void start_gpu_pass(const ReplayState &state);
    void end_gpu_pass();
    void read_gpu_timing(uint64_t frame);
    void begin_segment();
    void finish_segment(uintptr_t defer_queue = 0);
    void publish_segment(int64_t completed, uint64_t frame);
    void pace_present(unsigned interval);
    bool use_dxgi_vsync(unsigned interval);
    void measure_display();
    void report_display();
    struct PipelineScan {
        std::span<const std::span<const std::byte>> lists;
        uintptr_t queue;
        uint64_t skip = 0;
        unsigned queued = 0;
        bool active = false, attempted = false;
        // OP_SET_RT carries enough information to build a PSO even when
        // the attachment has never had GPU storage. No views are created.
        struct Targets {
            std::array<ColorTarget, 8> colors;
            DepthTarget depth;
        };
        std::unique_ptr<Targets> targets{};
    };
    const bool scan_pipelines_ = [] {
        const auto *value = std::getenv("DM_D3D12_SCAN_PIPELINES");
        return value && std::string_view(value) == "1";
    }();
    void replay(std::span<const std::byte> records, ReplayState &state, PipelineScan *scan, unsigned depth = 0);
    uint64_t guest_program_serial(const prog_t *program, bool cache);
    void update_guest(uint64_t address, std::span<const std::byte> data);
    void invalidate_uploads(uint64_t address, uint64_t bytes);
    void copy(const p_copy_b2b &copy);
    void fill(const p_clear_buf &fill);
    void dispatch(const p_dispatch &command, ID3D12PipelineState *pipeline, const p_bind_buf &binding);
    void select_target(std::span<const std::byte> payload, ReplayState &state, PipelineScan *scan);
    void transfer_blocks(ColorTarget &target, Texture &sampled, bool encode);
    Attachment select_color(const tex_t &texture, const view_t *view, ColorTarget *preview);
    Attachment select_depth(const tex_t &texture, const view_t *view, DepthTarget *preview);
    void clear_texture(std::span<const std::byte> payload);
    void copy_texture(std::span<const std::byte> payload);
    void copy_guest_texture_buffer(std::span<const std::byte> payload, int64_t row_stride, bool upload);
    void copy_textures(std::span<const std::byte> payload);
    void evaluate_dlss(std::span<const std::byte> payload);
#ifdef NVN_D3D12_FSR3
    bool temporal_dlss(const p_dlss &evaluation, const p_copy_t2t &copy);
    bool temporal_blit(const TemporalFrame &, ColorTarget &, const NVNcopyRegion &, bool, uint64_t);
    bool temporal_scene(ColorTarget &target);
#endif
    void blit_texture(ID3D12Resource *source, D3D12_RESOURCE_STATES before, ColorTarget &destination,
                      const NVNcopyRegion &source_region, const NVNcopyRegion &destination_region,
                      bool linear, bool flip_y = false, bool source_srgb = false, bool dest_srgb = false,
                      const DepthFormat *depth = nullptr, bool flip_x = false,
                      SpatialPass spatial = SpatialPass::none);
    ComPtr<ID3D12Resource> stage_texture(Texture &texture, const tex_t &object,
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> &footprints, bool background = false, unsigned helpers = 0);
    Texture create_texture(int format, uint32_t width, uint32_t height, uint16_t levels,
                           uint32_t depth, uint32_t layers, bool foreground = false);
    void consume_prefetch(const tex_t &object);
    void upload_texture(Texture &texture, const tex_t &object, ComPtr<ID3D12Resource> upload = {});
    void prepare_texture(Texture &texture, const tex_t &object);
    void refresh_linear_texture(Texture &texture, const tex_t &object);
#ifdef NVN_D3D12_ASTC
    bool decode_astc_level(const tex_t &object, unsigned level, unsigned layer,
                           const D3D12_SUBRESOURCE_FOOTPRINT &layout,
                           uint8_t *mapped, bool background, unsigned helpers);
#endif
    void draw(std::span<const std::byte> payload, bool indexed, const GraphicsProgram *program,
              ColorTarget *target, Texture *texture, BlendMode blend, const DrawRegion &region);
    void warm_next_recipe(const GraphicsPipelineCache::Recipe *recipe = nullptr);
    void warm_graphics(uint64_t serial, const GuestProgram &program);
    void prepare_history_graphics(GraphicsPipelineCache::Job &job, GuestPipeline &geometry,
                                  GuestPipeline &read_only_geometry, const GraphicsShader &vertex,
                                  const GraphicsShader &fragment, const GuestPipelineKey &key);
    void graphics_root(GuestPipeline &geometry, const GraphicsShader &vertex, const GraphicsShader &fragment,
                       bool read_only_storage = false);
    std::span<const std::byte> draw_vertex_code(const GraphicsShader &vertex, const GraphicsShader &fragment,
                                                bool lower_left) const {
        if (guest_access_.linked_shader) {
            const auto linked = guest_access_.linked_shader(vertex.name, fragment.name, lower_left ? ".lower-left" : "", "vs");
            if (!linked.empty()) return linked;
        }
        return lower_left ? vertex.lower_left_code : vertex.code;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC graphics_desc(const GuestPipelineKey &key, const GraphicsShader &vertex,
        const GraphicsShader &fragment, ID3D12RootSignature *root, std::array<D3D12_INPUT_ELEMENT_DESC, 32> &input,
        bool read_only_storage = false);
    bool can_use_read_only_storage(const GraphicsShader &vertex, const GraphicsShader &fragment,
                                   const ReplayState &state) const;
    struct DepthQueryDraw {
        const GuestBindings *bindings = nullptr;
        p_draw_idx command{};
    };
    bool batch_affine(std::span<const std::byte> payload, std::span<const std::byte> &records,
                      ReplayState &state, const GuestPipeline::State &pipeline, p_draw_idx &batch);
    void draw_guest(std::span<const std::byte> payload, bool indexed, ColorTarget &target, unsigned level,
                    ReplayState &state, PipelineScan *scan, std::span<const std::byte> &records,
                    DepthQueryDraw &repeat, unsigned nesting);
    void issue_indexed(const p_draw_idx &command, UINT count);
    void dispatch_guest(const p_dispatch &command, GuestProgram &program, const ReplayState &state);
    bool bind_guest_resources(const GuestBindings &layout, const ReplayState &state,
                              int base_instance, const p_dispatch *dispatch, bool trace_inputs,
                              std::vector<ComputeImage> *images = nullptr,
                              DepthTarget *read_only_depth = nullptr, unsigned color_slots = 0xff,
                              bool writes_tiles = false, ColorTarget *overwrite = nullptr,
                              GatherMatch *gather = nullptr);
    bool covers_feedback_target(const p_draw_idx &cmd, const GuestPipelineKey &key,
                                const ReplayState &state, const D3D12_VERTEX_BUFFER_VIEW &vertices, bool doubles_z);
    ID3D12Resource *rotate_feedback(ColorTarget &target);
    void exchange_feedback(ColorTarget &target, unsigned slot);
    D3D12_CPU_DESCRIPTOR_HANDLE bind_compute_image(const ReplayState &state, const GuestBinding &entry,
                                                   std::vector<ComputeImage> &images);
    void copy_compute_image(const ComputeImage &binding, bool writeback);
    void writeback_compute_images(std::span<const ComputeImage> images);
    ID3D12Resource *prepare_sampled_slice(const D3D12_RESOURCE_DESC &shape);
    D3D12_GPU_VIRTUAL_ADDRESS input_buffer(uint64_t address, uint64_t size);
    D3D12_VERTEX_BUFFER_VIEW align_vertices(const NVNbufferRange &range, unsigned stride, va_st attribute);
    D3D12_VERTEX_BUFFER_VIEW decode_packed_vertices(const NVNbufferRange &range, unsigned stride, va_st attribute);
    void set_draw_region(const ColorTarget &target, const DrawRegion &region, unsigned level = 0);
    bool resolve_indexed_indirect(p_draw_idx &draw);
    void emit_draw(std::span<const std::byte> payload, bool indexed, bool guest, bool byte_restart = false,
                   std::string_view vertex = {}, std::string_view fragment = {}, uint64_t compact = 0,
                   std::span<const uint32_t> projected = {});
    struct UploadSlice {
        ID3D12Resource *resource;
        UINT64 offset;
        std::byte *memory;
        size_t capacity;
    };
    UploadSlice reserve_upload(size_t bytes, bool constant);
    std::pair<ID3D12Resource *, UINT64> stage_bytes(std::span<const std::byte> data, bool constant);
    D3D12_GPU_VIRTUAL_ADDRESS upload_bytes(std::span<const std::byte> data, bool constant);
    struct ConstantUpload {
        D3D12_GPU_VIRTUAL_ADDRESS gpu;
        D3D12_CPU_DESCRIPTOR_HANDLE view{};
    };
    ConstantUpload &create_constant(std::span<const std::byte> data);
    std::span<const std::byte> guest_bytes(uint64_t address, uint64_t size);
    void copy_color_to_readback(ColorTarget &target);
    ID3D12Resource *copy_feedback(ColorTarget &target, bool dimensions_only = false);
    void report_timestamp(std::span<const std::byte> payload);
    void begin_occlusion();
    void end_occlusion();
    void resolve_occlusion();
    void resolve_timestamps();
    uint64_t samples_passed(TimestampPage::Samples range) const;
    void read_timestamps();
    DescriptorPage &reserve_descriptors(UINT views, UINT samplers);

    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    using GraphicsList = ID3D12GraphicsCommandList;
    RecordingList list_;
    const bool threaded_recording_ = [] {
        const auto *value = std::getenv("DM_D3D12_RECORD_THREAD");
        return !value || std::string_view(value) != "0";
    }();
    // Start with a small prefix, then leave more encoding work in the
    // tail once the GPU has enough draws to overlap recording.
    static constexpr std::array dense_submit_draws{64u, 192u, 300u, 448u, 520u, 780u};
    // Reserve the storage copy boundary even if the GPU exhausts the
    // scheduled prefixes early and we split the remaining work twice.
    static constexpr size_t normal_prefixes = dense_submit_draws.size() + 1;
    static constexpr size_t max_prefixes = normal_prefixes + 2;
    unsigned recovery_draw_ = 0, recovery_splits_ = 0;
    std::array<ComPtr<ID3D12GraphicsCommandList>, max_prefixes> spare_lists_;
    ComPtr<ID3D12Fence> fence_;
    // Observe queue progress without advancing the guest completion fence.
    ComPtr<ID3D12Fence> prefix_fence_;
    uint64_t prefix_mark_ = 0;
    unsigned last_prefix_draw_ = 0, advanced_prefixes_ = 0;
    bool spread_prefixes_ = false;
    unsigned dispatch_draw_ = 0, dispatch_run_ = 0;
    bool dispatch_submitted_ = false;
    bool dispatch_prefix_due()
    {
        // Draw thresholds stall during long compute runs. Feed the GPU
        // once from the middle of a dense segment, leaving a final split.
        if (spread_prefixes_ || dispatch_submitted_ || !prefix_fence_ || prefix_limit_ != dense_submit_draws.size() ||
            prefixes_submitted_ < 2 || prefixes_submitted_ + 1 >= prefix_limit_ ||
            prefix_draws_ - last_prefix_draw_ < 32)
            return false;
        if (dispatch_draw_ != prefix_draws_) {
            dispatch_draw_ = prefix_draws_;
            dispatch_run_ = 0;
        }
        // Ordinary sample queries can resume on the next draw. Keep
        // feedback queries, predication and physical bindings intact.
        if (++dispatch_run_ != 13 || physical_map_.gpu || predicated_ ||
            (query_open_ && feedback_query_group_ && feedback_query_group_ == feedback_group_ &&
             samples_.end == feedback_query_))
            return false;
        dispatch_submitted_ = true;
        return true;
    }
    bool prefix_consumed()
    {
        // Poll at most once per 16 draws. Avoid short lists when the GPU
        // catches up immediately.
        if (spread_prefixes_ || !prefix_fence_ || !prefixes_submitted_ || prefix_draws_ % 16 ||
            prefix_draws_ - last_prefix_draw_ < 48 || prefix_fence_->GetCompletedValue() != prefix_mark_)
            return false;
        ++advanced_prefixes_;
        return true;
    }
    bool draw_prefix_due()
    {
        // Closing the list ends the active query and forces full copies
        // for the next feedback reader. Keep short groups together, but
        // bound the delay when many draws share the same attachments.
        if (feedback_query_group_ && feedback_query_group_ == feedback_group_ &&
            query_open_ && samples_.end == feedback_query_ && prefix_draws_ - feedback_query_draw_ < 24)
            return false;
        if (prefixes_submitted_ < prefix_limit_) {
            if (prefix_draws_ >= prefix_thresholds_[prefixes_submitted_]) return true;
            // A large upload in the first half of a long opening list
            // can leave the queue idle. Keep cheap visibility draws together.
            if (!prefixes_submitted_ && prefix_draws_ == 64 && prefix_fence_ &&
                prefix_thresholds_[0] == 128 && prefix_thresholds_[1] >= 256 &&
                timing_.upload - segment_upload_start_ >= (1u << 20))
                return true;
            if (!prefix_consumed()) return false;
            // A burst of cheap draws can spend the last progress signal
            // hundreds of draws before the planned split. Cover the gap
            // with one intermediate list and the original final split.
            if (prefixes_submitted_ + 1 == dense_submit_draws.size()) {
                const auto previous = prefix_thresholds_[prefix_thresholds_.size() - 2];
                recovery_draw_ = recovery_split(prefix_draws_, previous, prefix_thresholds_.back());
            }
            return true;
        }
        if (!recovery_draw_ || prefix_draws_ < recovery_draw_) return false;
        ++recovery_splits_;
        recovery_draw_ = recovery_splits_ == 1 ? recovery_end(prefix_draws_, prefix_thresholds_.back()) : 0;
        return true;
    }
    ComPtr<IDXGISwapChain3> swap_;
    windows_lsfg::Presenter lsfg_;
    const bool hvx_fg_ = std::getenv("DM_LSFG_HVX") != nullptr;
    // A full-window copy restores both resource states. Keep the closed
    // list, its allocator and any blit descriptors together for up to three
    // guest buffers paired with the two swap-chain buffers.
    struct PresentCopy {
        std::shared_ptr<TargetRange> placement;
        ComPtr<ID3D12Resource> source, back;
        D3D12_RESOURCE_STATES before{};
        bool lower_left = false;
        std::vector<DescriptorPage> pages;
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commands;
    };
    std::array<PresentCopy, 6> present_copies_{};
    ID3D12CommandList *repeat_copy_ = nullptr;
    uint64_t repeat_signal_ = 0;
    // Collect the worker result before the next submission, swap-chain
    // access or window detach. Never queue a second flip.
    std::thread present_worker_;
    std::mutex present_mutex_;
    std::condition_variable present_cv_;
    bool present_pending_ = false, present_requested_ = false, stop_present_ = false;
    HRESULT present_result_ = S_OK;
    void finish_present();
    void dispatch_present(ID3D12CommandList *copy);
    std::shared_ptr<TargetRange> pending_present_range_;
    ComPtr<ID3D12Resource> pending_present_source_, pending_present_backbuffer_;
    uint64_t pending_present_fence_ = 0;
    uint64_t pending_game_fence_ = 0, pending_game_frame_ = 0;
    uintptr_t pending_game_queue_ = 0;
    int64_t pending_frame_stamp_ = 0;
    std::unique_ptr<void, decltype(&CloseHandle)> game_fence_event_{nullptr, CloseHandle};
    uint64_t game_event_value_ = 0;
    const bool defer_present_copy_ = std::getenv("DM_D3D12_DEFER_PRESENT_COPY") != nullptr;
    const bool dxgi_vsync_ = std::getenv("DM_D3D12_DXGI_VSYNC") != nullptr;
    HWND present_window_ = nullptr;
    HMONITOR present_monitor_ = nullptr;
    bool monitor_at_guest_rate_ = false, display_occluded_ = false;
    std::unique_ptr<void, decltype(&CloseHandle)> present_timer_{nullptr, CloseHandle};
    int64_t present_frequency_ = 0, previous_present_ = 0;
    std::array<ComPtr<ID3D12DescriptorHeap>, 3> backbuffer_rtvs_;
    void update_backbuffer_views();
    void resize_present_output(DXGI_SWAP_CHAIN_DESC1 &desc);
    const bool borderless_ = [] {
        const auto *value = std::getenv("DM_WINDOWS_BORDERLESS");
        return value && std::string_view(value) == "1";
    }();
    void spatial_resolve(ColorTarget &source, ColorTarget &target, ColorTarget &intermediate,
                         const NVNcopyRegion &sr, const NVNcopyRegion &dr, bool flip);
    ColorTarget spatial_intermediate_{}, scene_intermediate_{};
    uint64_t spatial_frame_ = UINT64_MAX;
    PresentInfo frame_info_{};
    bool temporal_failed_ = false;
    struct Scene {
#ifdef NVN_D3D12_FSR3
        std::map<uint64_t, SceneCamera> cameras;
        SceneCamera previous;
#endif
        uint64_t frame = UINT64_MAX, last = UINT64_MAX, depth = 0, color = 0;
        bool resolving = false;
        unsigned width = 0, height = 0, output = 0;
        std::array<float, 2> jitter{};
        std::map<uint64_t, unsigned> shifted;
    } scene_;
    const bool use_sgsr2_ = [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALER");
        return value && std::string_view(value) == "sgsr2";
    }();
#ifdef NVN_D3D12_FSR3
    std::unique_ptr<TemporalUpscaler> temporal_upscaler_;
    uint64_t temporal_network_ = 0;
    const bool temporal_requested_ = use_sgsr2_ || [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALER");
        return value && std::string_view(value) == "fsr3";
    }();
#endif
    std::unique_ptr<HexagonPipeline> hexagon_;
    uint64_t hexagon_frames_ = 0;
    const bool use_hexagon_ = [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALER");
        return value && std::string_view(value) == "hexagon";
    }();
    const bool use_sgsr_ = [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALER");
        return value && std::string_view(value) == "sgsr";
    }();
    // Independent switches for controlled image and timing comparisons.
    const bool sgsr_lod_ = (use_sgsr_ || use_sgsr2_) && !std::getenv("DM_SGSR_NO_LOD");
    const bool sgsr_af_ = use_sgsr_ && std::getenv("DM_SGSR_AF4");
    const bool sgsr_detail_ = (use_sgsr_ || use_sgsr2_) && !std::getenv("DM_SGSR_NO_DETAIL");
    uint64_t sgsr_resolve_frame_ = UINT64_MAX;
    unsigned sgsr_width_ = 0, sgsr_height_ = 0;
    void remember_sgsr_scene(unsigned w, unsigned h, unsigned ow, unsigned oh)
    {
        const float ratio = std::max(float(w) / ow, float(h) / oh);
        const float bias = std::max(-0.75f, std::log2(ratio));
        if (bias != sgsr_bias_) scene_samplers_.clear();
        sgsr_bias_ = bias;
        sgsr_width_ = w;
        sgsr_height_ = h;
        sgsr_resolve_frame_ = presented_frames_;
    }
    float sgsr_bias_ = 0.f;
    bool sgsr_logged_ = false;
    const bool spatial_upscale_ = use_sgsr_ || use_hexagon_ || [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALER");
        return value && std::string_view(value) == "fsr1";
    }();
    const std::string scene_pairs_ = [this] {
        const char *pairs = spatial_upscale_ ? std::getenv("DM_D3D12_FSR1_SCENE") : nullptr;
#ifdef NVN_D3D12_FSR3
        if (temporal_requested_) pairs = std::getenv("DM_D3D12_FSR3_SCENE");
#endif
        if (!pairs) pairs = std::getenv("DM_D3D12_FPS_SCENE");
        return std::string(pairs ? pairs : "");
    }();
    const bool upscale_sharpening_ = [] {
        const auto *value = std::getenv("DM_WINDOWS_UPSCALE_SHARPENING");
        return !value || std::string_view(value) != "0";
    }();
    ComPtr<ID3D12RootSignature> compute_root_, graphics_root_;
    std::array<ComPtr<ID3D12RootSignature>, 9> blit_roots_;
    std::array<std::map<DXGI_FORMAT, ComPtr<ID3D12PipelineState>>, 9> blit_pipelines_;
    std::unordered_map<const void *, ComPtr<ID3D12PipelineState>> compute_programs_;
    std::unordered_map<const void *, GraphicsProgram> graphics_programs_;
    std::unordered_map<uint64_t, GuestProgram> guest_programs_;
    std::unordered_map<const prog_t *, uint64_t> bound_programs_;
    std::map<uint64_t, uint64_t> readable_ranges_;
    ReadablePages readable_pages_;
    const bool cache_guest_pages_ = [] {
        const auto *value = std::getenv("DM_D3D12_CACHE_GUEST_PAGES");
        return value && std::string_view(value) == "1";
    }();
    std::map<std::tuple<uint64_t, uint64_t, bool>, GuestPipeline> guest_pipelines_;
    std::unique_ptr<GraphicsPipelineCache> pipeline_library_;
    GuestAccess guest_access_{};
    bool startup_scheduled_ = false;
    std::unordered_map<uint64_t, ColorTarget> targets_;
    using DepthStorageMap = std::map<DepthStorage, DepthTarget>;
    DepthStorageMap depth_storage_;
    std::unordered_map<uint64_t, DepthStorageMap::iterator> depth_targets_;

    DepthTarget &depth_target(uint64_t serial) { return depth_targets_.at(serial)->second; }

    DepthStorageMap::node_type release_depth(uint64_t serial)
    {
        auto entry = depth_targets_.extract(serial);
        if (entry.empty() || --entry.mapped()->second.references) return {};
        return depth_storage_.extract(entry.mapped());
    }
    ComPtr<ID3D12DescriptorHeap> null_target_heap_;
    std::unordered_map<uint64_t, Texture> textures_;
    using SampledSliceShape = std::tuple<DXGI_FORMAT, UINT64, UINT, UINT16, D3D12_TEXTURE_LAYOUT, UINT64>;
    struct SampledSlice {
        SampledSliceShape shape;
        ComPtr<ID3D12Resource> resource;
        uint64_t bytes, last_used;
    };
    std::vector<SampledSlice> sampled_slices_;
    uint64_t sampled_slice_bytes_ = 0;
    const bool pool_sampled_slices_ = [] {
        const char *value = std::getenv("DM_D3D12_POOL_SAMPLED_SLICES");
        return value && std::string_view(value) == "1";
    }();
    using TargetShape = std::tuple<UINT, UINT, DXGI_FORMAT, UINT>;
    using LayerShape = std::tuple<UINT, UINT, DXGI_FORMAT, UINT, UINT, bool>;
    const bool reuse_layers_ = [] {
        const auto *value = std::getenv("DM_D3D12_REUSE_LAYERED_TARGETS");
        return value && std::string_view(value) == "1";
    }();
    // Layered targets may only recur at scene boundaries. Keep their
    // lifetime independent of the changing 2D render resolution.
    static constexpr UINT64 layer_budget = 16u << 20;
    static constexpr uint64_t layer_lifetime = 14400;
    UINT64 layer_bytes_ = 0;
    uint64_t layer_expiry_ = UINT64_MAX;
    std::multimap<LayerShape, ColorTarget> idle_layers_;
    uint64_t pool_epoch_ = 0;
    const unsigned retain_targets_ = [] {
        const auto *value = std::getenv("DM_D3D12_RETAIN_TARGETS");
        if (value && std::string_view(value) == "2") return 2u;
        return value && std::string_view(value) == "1" ? 1u : 0u;
    }();
    const unsigned target_lifetime_ = retain_targets_ == 2 ? 4800 : 600;
    uint64_t next_target_expiry_ = UINT64_MAX;
    bool reserve_target_space(UINT64 bytes);
    const bool reuse_color_targets_ = std::getenv("DM_D3D12_DISABLE_COLOR_TARGET_REUSE") == nullptr;
    const bool reuse_depth_targets_ = std::getenv("DM_D3D12_DISABLE_DEPTH_TARGET_REUSE") == nullptr;
    struct EarlySubmission {
        unsigned count;
        bool adaptive;
    };
    const EarlySubmission early_submission_ = [] {
        const auto *value = std::getenv("DM_D3D12_EARLY_SUBMIT");
        const std::string_view option = value ? value : "";
        if (option == "adaptive6") return EarlySubmission{6, true};
        if (option == "adaptive3") return EarlySubmission{3, true};
        if (option == "adaptive") return EarlySubmission{2, true};
        if (option == "2") return EarlySubmission{2, false};
        return EarlySubmission{option == "1" ? 1u : 0u, false};
    }();
    const bool space_submits_ = [] {
        const auto *value = std::getenv("DM_D3D12_SPACE_SUBMITS");
        return value && std::string_view(value) == "1";
    }();
    const bool burst_submit_ = [] {
        const char *value = std::getenv("DM_D3D12_BURST_SUBMIT");
        return value && std::string_view(value) == "1";
    }();
    unsigned uploads_at_prefix_ = 0;
    uint64_t segment_upload_start_ = 0;
    unsigned prefix_limit_ = 0, prefixes_submitted_ = 0, prefix_draws_ = 0;
    decltype(ReplayState::segment_draws) segment_draws_{};
    decltype(ReplayState::average_draws) average_draws_{};
    const std::vector<SubmitPlan> submit_plans_ = submit_plans(std::getenv("DM_D3D12_SUBMIT_DRAWS"));
    size_t segment_index_ = 0;
    bool queue_submission_ = false;
    unsigned previous_segment_draws_ = 0;
    std::array<unsigned, dense_submit_draws.size()> prefix_thresholds_{160u, 400u};
    std::multimap<TargetShape, ColorTarget> available_color_targets_;
    std::multimap<TargetShape, DepthTarget> available_depth_targets_;
    std::vector<uint64_t> recycled_depth_serials_;
    UINT64 available_target_bytes_ = 0;
    const unsigned place_targets_ = [] {
        const auto *value = std::getenv("DM_D3D12_PLACE_TARGETS");
        if (value && std::string_view(value) == "2") return 2u;
        return value && std::string_view(value) == "1" ? 1u : 0u;
    }();
    // Two default-aligned full-HD color attachments can exceed 16 MiB.
    const size_t page_units_ = place_targets_ == 2 ? TargetPage::units : 256;
    const unsigned spare_limit_ = place_targets_ == 2 ? 2 : 1;
    std::vector<std::weak_ptr<TargetPage>> target_pages_, sampled_pages_;
    const bool place_sampled_ = [] {
        const auto *option = std::getenv("DM_D3D12_PLACE_SAMPLED");
        return option && std::string_view(option) == "1";
    }();
    bool place_sampled(Texture &texture, const D3D12_RESOURCE_DESC &desc);
    std::vector<uint64_t> recycled_color_serials_;
    std::vector<std::pair<ColorTarget *, D3D12_RESOURCE_STATES>> attachment_transitions_;
#ifdef NVN_D3D12_ASTC
    static constexpr unsigned astc_threads = 4;
    using AstcContext = std::unique_ptr<astcenc_context, decltype(&astcenc_context_free)>;
    struct Decoder {
        std::map<int, AstcContext> contexts;
        std::vector<uint8_t> blocks, rgba;
    } decoder_, background_decoder_;
    // A context is mutable during decompression. Publish a separate unused
    // instance for the first foreground call, never the worker's decoder.
    std::mutex decoder_lock_;
    std::map<int, AstcContext> spare_decoders_;
    const bool warm_decoders_ = [] {
        const auto *value = std::getenv("DM_D3D12_WARM_DECODERS");
        return value && std::string_view(value) == "1";
    }();
#endif
    std::unordered_map<uint64_t, uint64_t> texture_handles_;
    std::unordered_map<uintptr_t, ReplayState> queues_;
    std::vector<Buffer> buffers_;
    std::map<uint64_t, Buffer> shader_storage_;
    std::multimap<uint64_t, Buffer> available_shader_storage_;
    static constexpr uint64_t storage_page_size = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    static constexpr size_t max_idle_storage = 256;
    // Retain up to 32 MiB on demand. Bursts above 256 mapped pages
    // otherwise recreate and map the excess every frame on UMA.
    static constexpr size_t max_idle_mapped_storage = 512;
    const bool pool_storage_ = [] {
        const auto *value = std::getenv("DM_D3D12_POOL_STORAGE");
        return value && std::string_view(value) == "1";
    }();
    const bool split_storage_copy_ = pool_storage_ && [] {
        const auto *value = std::getenv("DM_D3D12_SPLIT_STORAGE_COPY");
        return value && std::string_view(value) == "1";
    }();
    // Only resources that have passed the segment fence enter this pool.
    std::vector<ComPtr<ID3D12Resource>> small_storage_;
    struct MappedStorage {
        ComPtr<ID3D12Resource> gpu;
        std::byte *data;
    };
    std::vector<MappedStorage> mapped_storage_;
    bool try_mapped_storage_ = pool_storage_ && [] {
        const auto *value = std::getenv("DM_D3D12_MAPPED_STORAGE");
        return value && std::string_view(value) == "1";
    }();
    bool acquire_mapped_storage(Buffer &storage);
    struct StorageReadback {
        ComPtr<ID3D12Resource> resource;
        std::byte *mapped = nullptr;
    };
    std::vector<StorageReadback> storage_pages_;
    UploadCache<std::pair<uint64_t, uint64_t>, D3D12_GPU_VIRTUAL_ADDRESS> vertex_uploads_;
    struct WatchedInput { uint64_t ticket = 0, segment = 0, version = 0; size_t offset = 0; };
    std::map<std::pair<uint64_t, uint64_t>, WatchedInput> watched_inputs_;
    UploadPage input_page_;
    static constexpr size_t input_capacity = 64u << 20;
    static constexpr size_t large_input_capacity = 96u << 20;
    bool tried_large_input_page_ = false;
    UploadPage make_input_page(size_t capacity);

    using MeshKey = std::tuple<uint64_t, uint64_t, uint64_t, uint64_t>;
    struct CompactMesh {
        ComPtr<ID3D12Resource> resource;
        UINT vertex_bytes = 0;
        uint64_t vertex_version = 0, index_version = 0;
        PositionReuse reuse;
        size_t bytes = 0;
        std::vector<std::byte> vertices, indices;
        bool rejected = false;
    };
    std::map<MeshKey, CompactMesh> compact_meshes_;
    CompactMesh *pending_mesh_ = nullptr;
    MeshKey pending_key_{};
    size_t mesh_bytes_ = 0;
    uint64_t input_version_ = 0;
    uint64_t compact_positions(const p_draw_idx &cmd, const NVNbufferRange &range, D3D12_VERTEX_BUFFER_VIEW &view);
    void prepare_positions();
    struct Projection {
        ProjectedPositions subset;
        unsigned index_stride = 0;
        PositionTransform transform{};
        uint64_t vertex_version = 0, index_version = 0, first = 0, last = 0;
        unsigned width = 0, height = 0;
        bool rejected = false;
    };
    std::map<std::pair<MeshKey, unsigned>, Projection> projections_;
    Projection *pending_projection_ = nullptr;
    MeshKey pending_projection_key_{};
    std::span<const uint32_t> project_positions(const p_draw_idx &cmd, const NVNbufferRange &range,
        D3D12_GPU_VIRTUAL_ADDRESS vb, const ReplayState &state, const GraphicsShader &vertex);
    void prepare_projection();

    uint64_t input_segment_ = 0;
    bool input_full_ = false;
    const bool watch_inputs_ = [] {
        const auto *value = std::getenv("DM_D3D12_WATCH_INPUTS");
        return value && std::string_view(value) == "1";
    }();
    UploadCache<std::pair<uint64_t, uint64_t>, ConstantUpload> constant_uploads_;
    // Keep one GPU-patched uniform allocation across completed segments.
    ComPtr<ID3D12Resource> constant_snapshot_;
    bool constant_snapshot_busy_ = false;
    const bool affine_instances_ = [] {
        const auto *value = std::getenv("DM_D3D12_AFFINE_INSTANCES");
        return value && std::string_view(value) == "1";
    }();
    const bool compact_positions_ = watch_inputs_ && [] {
        const auto *value = std::getenv("DM_D3D12_COMPACT_POSITIONS");
        return value && std::string_view(value) == "1";
    }();
    const bool project_positions_ = watch_inputs_ && [] {
        const auto *value = std::getenv("DM_D3D12_PROJECT_POSITIONS");
        return value && std::string_view(value) == "1";
    }();
    std::map<uint64_t, D3D12_GPU_VIRTUAL_ADDRESS> support_uploads_;
    struct DriverUpload {
        std::array<std::byte, DMSH_DRV_SIZE> data;
        std::array<NVNbufferRange, DMSH_C0_SSBO_SLOTS> storage{};
        int base_instance = 0;
        bool graphics = false;
        D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    };
    std::array<DriverUpload, 6> driver_uploads_;
    UploadCache<std::tuple<uint64_t, uint64_t, uint32_t, uint32_t>, D3D12_VERTEX_BUFFER_VIEW> packed_vertex_uploads_;
    D3D12_GPU_VIRTUAL_ADDRESS zero_vertex_input_ = 0;
    Buffer physical_map_, physical_flags_, physical_writes_;
    std::vector<UploadPage> upload_pages_;
    // Bound the additional high-water mark of the reusable upload pages.
    static constexpr size_t texture_page_budget = 2u << 20;
    size_t texture_page_used_ = 0;
    const bool pool_texture_uploads_ = [] {
        const auto *value = std::getenv("DM_D3D12_POOL_TEXTURE_UPLOADS");
        return value && std::string_view(value) == "1";
    }();
    const unsigned packed_capacity_ = [] {
        const auto *value = std::getenv("DM_D3D12_RETAIN_PACKED");
        if (value && std::string_view(value) == "2") return 64u * 1024 * 1024;
        return value && std::string_view(value) == "1" ? 8u * 1024 * 1024 : 0u;
    }();
    struct PackedStream {
        std::vector<std::byte> source;
        D3D12_VERTEX_BUFFER_VIEW view;
        uint64_t ticket = 0;
    };
    std::map<std::tuple<uint64_t, uint64_t, unsigned, unsigned, unsigned>, PackedStream> packed_streams_;
    UploadPage packed_page_;
    size_t packed_shadow_bytes_ = 0;
    bool packed_full_ = false;
    const bool measure_input_cost_ = std::getenv("DM_D3D12_MEASURE_INPUT_COST") != nullptr;
    std::vector<DescriptorPage> descriptor_pages_;
    const bool separate_present_ = defer_present_copy_ && std::getenv("DM_D3D12_SEPARATE_PRESENT") != nullptr;
    const bool overlap_present_ = separate_present_ && [] {
        const auto *value = std::getenv("DM_D3D12_OVERLAP_PRESENT");
        return value && std::string_view(value) == "1";
    }();
    const bool async_game_ = separate_present_ && [] {
        const auto *value = std::getenv("DM_D3D12_ASYNC_GAME");
        return value && std::string_view(value) == "1";
    }();
    bool recording_present_ = false;
    ComPtr<ID3D12CommandAllocator> alternate_allocator_;
    ComPtr<ID3D12GraphicsCommandList> alternate_list_;
    std::vector<DescriptorPage> alternate_pages_;
    CpuDescriptorPages cpu_views_, cpu_samplers_;
    D3D12_CPU_DESCRIPTOR_HANDLE null_cbv_{};
    using SampledViewKey = std::tuple<uintptr_t, uint64_t, DXGI_FORMAT, D3D12_SRV_DIMENSION,
                                      UINT, UINT, UINT, UINT, UINT, UINT>;
    std::map<SampledViewKey, D3D12_CPU_DESCRIPTOR_HANDLE> srv_descriptors_;
    struct RetainedViews {
        struct Slot {
            ComPtr<ID3D12Resource> resource;
            SampledViewKey key{};
            D3D12_CPU_DESCRIPTOR_HANDLE handle{};
            uint64_t segment = 0;
        };
        std::array<Slot, 2048> slots{};
        CpuDescriptorPages pages;
        std::array<std::vector<unsigned>, 2> used;

        void begin(uint64_t segment)
        {
            // Release resources unused during the last complete segment.
            auto &stale = used[segment % 2];
            for (auto i : stale)
                if (slots[i].segment != segment - 1) slots[i].resource.Reset();
            stale.clear();
        }

        D3D12_CPU_DESCRIPTOR_HANDLE lookup(ID3D12Device *device, uint64_t segment, ID3D12Resource *image,
                                           const SampledViewKey &key, const D3D12_SHADER_RESOURCE_VIEW_DESC &desc)
        {
            const unsigned i = std::get<1>(key) % slots.size();
            auto &slot = slots[i];
            const bool hit = slot.resource.Get() == image && slot.key == key;
            // Descriptor copies may still be batched. Never overwrite a slot
            // already referenced in this segment, even across early submits.
            if (slot.segment == segment) return hit ? slot.handle : D3D12_CPU_DESCRIPTOR_HANDLE{};
            used[segment % 2].push_back(i);
            slot.segment = segment;
            if (!hit) {
                if (!slot.handle.ptr)
                    slot.handle = pages.allocate(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                // Hold the resource so pointer reuse cannot turn into a false hit.
                slot.resource = image;
                slot.key = key;
                device->CreateShaderResourceView(image, &desc, slot.handle);
            }
            return slot.handle;
        }
    };
    std::unique_ptr<RetainedViews> retained_views_;
    struct SampledBinding {
        uint64_t epoch = 0;
        uintptr_t address = 0;
        unsigned dimension = 0;
        D3D12_CPU_DESCRIPTOR_HANDLE descriptor{};
        ColorTarget *attachment = nullptr;
        uint64_t serial = 0;
        bool depth = false;
    };
    std::array<SampledBinding, 512> sampled_bindings_{};
    uint64_t sampled_binding_epoch_ = 1;
    const bool reuse_sampled_views_ = std::getenv("DM_D3D12_REUSE_SAMPLED_VIEWS") != nullptr;
    std::map<std::tuple<uintptr_t, uint64_t, uint64_t>, D3D12_CPU_DESCRIPTOR_HANDLE> uav_descriptors_;
    std::map<std::tuple<uintptr_t, uint64_t, uint64_t>, D3D12_CPU_DESCRIPTOR_HANDLE> raw_srv_descriptors_;
    std::unordered_map<uintptr_t, D3D12_CPU_DESCRIPTOR_HANDLE> sampler_descriptors_, scene_samplers_;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> view_sources_, sampler_sources_;
    const bool overlap_pool_release_ = std::getenv("DM_D3D12_OVERLAP_POOL_RELEASE") != nullptr;
    std::vector<TimestampPage> timestamp_pages_;
    std::vector<TimestampPage> occlusion_pages_;
    std::unordered_map<uint64_t, TimestampPage::Samples> pending_samples_;
    Buffer predicate_;
    bool predicated_ = false;
    D3D12_PREDICATION_OP skip_when_{};
    const bool gpu_predication_ = [] {
        const auto *value = std::getenv("DM_D3D12_GPU_PREDICATION");
        return value && std::string_view(value) == "1";
    }();
    void begin_draw_queries();
    std::vector<p_wait_event> pending_events_;
    TimestampPage::Samples samples_;
    size_t resolved_occlusion_ = 0;
    bool counting_ = false, query_open_ = false;
    std::unordered_set<uint64_t> pending_timestamp_reports_;
    UINT64 timestamp_frequency_ = 0;
    static constexpr UINT gpu_timing_slots = 4096;
    ComPtr<ID3D12QueryHeap> gpu_timing_queries_;
    ComPtr<ID3D12Resource> gpu_timing_readback_;
    UINT gpu_timing_used_ = 0;
    struct GpuComputeSample {
        UINT slot;
        unsigned kind;
        unsigned count = 1;
    };
    std::vector<GpuComputeSample> gpu_compute_samples_;
    std::array<UINT, max_prefixes> gpu_split_slots_{}, gpu_split_draws_{};
    int64_t last_present_end_ = 0;
    struct PassTiming {
        UINT slot, width, height;
        DXGI_FORMAT format;
        uint64_t serial;
        unsigned draws;
    };
    std::vector<PassTiming> gpu_passes_;
    bool gpu_pass_open_ = false;
    const unsigned gpu_draw_pass_ = [] {
        const auto *value = std::getenv("DM_D3D12_GPU_DRAW_PASS");
        if (value && std::string_view(value) == "all") return UINT_MAX;
        return value ? unsigned(std::strtoul(value, nullptr, 10)) : 0u;
    }();
    struct DrawTiming {
        UINT slot;
        unsigned draw;
        std::string vertex, fragment;
        unsigned depth, mask;
    };
    std::vector<DrawTiming> gpu_draws_;
    size_t timestamp_page_ = 0;
    size_t descriptor_page_ = 0;
    ID3D12DescriptorHeap *bound_views_ = nullptr;
    std::vector<ComPtr<ID3D12Resource>> temporary_;
    struct ComputeImageStorage {
        DXGI_FORMAT resource_format, uav_format;
        uint64_t width, bytes, last_used;
        UINT height;
        ComPtr<ID3D12Resource> resource;
    };
    std::vector<ComputeImageStorage> compute_image_pool_;
    uint64_t compute_image_pool_bytes_ = 0;
    struct UploadCommands {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> list;
    };
    std::vector<UploadCommands> upload_commands_;
    size_t submitted_uploads_ = 0;
    void submit_uploads();
    struct PreparedTexture {
        UploadCommands commands;
        tex_t object{};
        bool speculative = false;
        bool small_blocks = false;
        bool block_spare = false;
        bool medium_spare = false;
        bool release_staging = false;
        uint8_t speculative_refills = 0;
        bool copy_complete = false;
        uint64_t extra_bytes = 0, staging_bytes = 0;
        // The worker publishes copy_complete only after its private fence
        // has completed and it has released the staging allocation.
        uint64_t charge() const noexcept
        {
            return ready.load(std::memory_order_acquire) && copy_complete
                ? extra_bytes - staging_bytes : extra_bytes;
        }
        uint64_t medium_charge(uint64_t area) const noexcept
        {
            // The decoded image and its upload initially occupy two copies
            // of the base level. Only the image survives a private copy.
            return ready.load(std::memory_order_acquire) && copy_complete
                ? (area + 1) / 2 : area;
        }
        Texture texture;
        std::shared_ptr<std::vector<uint8_t>> snapshot;
        ComPtr<ID3D12Resource> upload;
        std::atomic<bool> ready{false};
        std::atomic<bool> failed{false};
    };
    std::map<uint64_t, std::shared_ptr<PreparedTexture>> prepared_textures_;
    // Retain at most one large, fully consumed snapshot for a later
    // registration of the same size. Only the foreground owns this slot.
    std::shared_ptr<std::vector<uint8_t>> spare_snapshot_;
    // Couple at most one retired, read-only BC image to the spare snapshot.
    // Only the replay thread touches this slot, never the upload worker.
    const bool retain_bc_ = [] {
        const auto *mode = std::getenv("DM_D3D12_RETAIN_BC");
        return mode && std::string_view(mode) == "1";
    }();
    uint64_t snapshot_serial_ = 0;
    nvn_texdesc snapshot_desc_{};
    Texture retired_bc_;
    const int prefetch_mode_ = [] {
        const auto *mode = std::getenv("DM_D3D12_PREFETCH_ASTC");
        return mode && mode[0] >= '1' && mode[0] <= '7' && !mode[1] ? mode[0] - '0' : 0;
    }();
    struct PrefetchLimits {
        uint64_t medium_pixels = 40u << 20;
        size_t deferred_count = 128;
        size_t deferred_bytes = 32u << 20;
    } prefetch_limits_;
    const bool independent_prefetch_ = [] {
        const auto *value = std::getenv("DM_D3D12_INDEPENDENT_PREFETCH");
        return value && std::string_view(value) == "1";
    }();
    const bool reserve_astc_space_ = independent_prefetch_ && [] {
        const auto *value = std::getenv("DM_D3D12_ASTC_REFILL");
        return value && std::string_view(value) == "1";
    }();
    const bool learn_small_astc_ = independent_prefetch_ && [] {
        const auto *value = std::getenv("DM_D3D12_SMALL_ASTC");
        return value && std::string_view(value) == "1";
    }();
    static constexpr uint64_t large_pixels = 4u << 20;
    std::map<uint64_t, std::shared_ptr<PreparedTexture>> deferred_textures_;
    size_t deferred_bytes_ = 0;
    std::atomic<bool> refill_pending_{false};
    static constexpr uint64_t array_budget = 128u << 20;
    static constexpr uint64_t block_budget = 96u << 20;
    const bool block_spare_enabled_ = independent_prefetch_ && [] {
        const auto *value = std::getenv("DM_D3D12_BLOCK_SPARE");
        return value && std::string_view(value) == "1";
    }();
    const bool block_window_ = block_spare_enabled_ && [] {
        const auto *value = std::getenv("DM_D3D12_BLOCK_WINDOW");
        return value && std::string_view(value) == "1";
    }();
    // Later BC registrations can arrive in bursts long after the shared
    // pool fills. Keep a rolling window separate from the single large slot.
    // Serial order follows registration. Never evict an in-flight copy.
    bool reserve_block_window(uint64_t bytes)
    {
        uint64_t available = 40u << 20;
        if (bytes > available) return false;
        for (const auto &[serial, job] : prepared_textures_)
            if (job->medium_spare) available -= job->charge();
        for (auto it = prepared_textures_.begin(); available < bytes && it != prepared_textures_.end();) {
            auto &job = *it->second;
            if (job.medium_spare && (job.ready.load(std::memory_order_acquire) ||
                                     job.failed.load(std::memory_order_relaxed))) {
                available += job.charge();
                it = prepared_textures_.erase(it);
            } else {
                ++it;
            }
        }
        return available >= bytes;
    }
    void forget_deferred(uint64_t serial)
    {
        if (deferred_textures_.empty()) return;
        auto node = deferred_textures_.extract(serial);
        if (!node.empty()) deferred_bytes_ -= node.mapped()->snapshot->size();
    }
    // Both kinds of immutable snapshot share the same deferred byte and
    // count caps. A learned request may always reclaim speculative space.
    bool reserve_deferred(size_t bytes)
    {
        while (deferred_textures_.size() >= prefetch_limits_.deferred_count ||
               bytes > prefetch_limits_.deferred_bytes - deferred_bytes_) {
            const auto it = std::ranges::find_if(deferred_textures_,
                [](const auto &entry) { return entry.second->speculative; });
            if (it == deferred_textures_.end()) return false;
            forget_deferred(it->first);
        }
        return true;
    }
    void refill_prefetch();
    void enqueue_prefetch(const std::shared_ptr<PreparedTexture> &job);
    std::unique_ptr<TextureUsage> texture_usage_, block_usage_;
    std::mutex prefetch_lock_;
    std::condition_variable prefetch_ready_;
    std::vector<std::weak_ptr<PreparedTexture>> prefetch_queue_;
    std::thread prefetch_worker_;
    const bool retire_prefetch_ = [] {
        const auto *mode = std::getenv("DM_D3D12_RETIRE_PREFETCH");
        return mode && std::string_view(mode) == "1";
    }();
    // Only completed, unpublished ASTC jobs may be handed back. Bound
    // outstanding destruction by both object count and base-level area.
    std::array<std::shared_ptr<PreparedTexture>, 32> discarded_textures_;
    size_t discarded_count_ = 0;
    uint64_t discarded_pixels_ = 0;
    void retire_prefetch(std::shared_ptr<PreparedTexture> &job);
    const unsigned retire_upload_minimum_ = [] {
        const char *value = std::getenv("DM_D3D12_RETIRE_UPLOADS");
        if (!value) return 0u;
        return std::string_view(value) == "2" ? 1u : 16u;
    }();
    bool refill_target_heap_ = false;
    bool refill_after_submit_ = false; // Replay thread only.
    std::array<ComPtr<ID3D12Heap>, 2> spare_target_heaps_;
    unsigned spare_count_ = 0;
    // A single completed batch may be queued or in destruction at a time.
    bool retiring_ = false;
    decltype(temporary_) retired_resources_;
    decltype(upload_commands_) retired_commands_;
    bool stopping_ = false;
    void prefetch_loop();
    // Owned by feedback_in_use_ until the segment's final fence.
    std::map<ID3D12Resource *, ID3D12Resource *> feedback_by_source_;
    const std::string feedback_triangle_ = [] {
        const auto *value = std::getenv("DM_D3D12_FEEDBACK_TRIANGLE");
        return std::string(value ? value : "");
    }();
    const std::string feedback_triangle_xyz_ = [] {
        const auto *value = std::getenv("DM_D3D12_FEEDBACK_TRIANGLE_XYZ");
        return std::string(value ? value : "");
    }();
    // Each exchange retains a distinct sampled image until the segment fence.
    struct FeedbackSpare {
        std::shared_ptr<TargetRange> placement;
        ComPtr<ID3D12Resource> color;
        ColorTarget *target = nullptr;
    };
    std::array<FeedbackSpare, 2> feedback_spares_{};
    unsigned exchanged_ = 0;
    bool exchanged_xyz_ = false;
    const bool group_feedback_ = [] {
        const auto *value = std::getenv("DM_D3D12_GROUP_FEEDBACK");
        return value && std::string_view(value) == "1";
    }();
    std::map<ColorTarget *, ID3D12Resource *> prior_feedback_;
    const std::string visibility_pair_ = [] {
        const auto *value = std::getenv("DM_D3D12_FEEDBACK_VISIBILITY");
        return std::string(value ? value : "");
    }();
    ComPtr<ID3D12QueryHeap> visibility_heap_;
    Buffer visibility_result_;
    std::vector<size_t> visibility_samples_;
    unsigned hidden_draws_ = 0;
    bool delay_feedback_ = false, conditional_feedback_ = false;
    void copy_visible_feedback(bool inverse);
    const bool predicate_feedback_ = group_feedback_ && [] {
        const auto *value = std::getenv("DM_D3D12_PREDICATE_FEEDBACK");
        return value && std::string_view(value) == "1";
    }();
    const bool test_feedback_ = std::getenv("DM_D3D12_TEST_FEEDBACK_PREDICATE") != nullptr;
    uint64_t feedback_group_ = 1;
    size_t feedback_query_ = 0;
    uint64_t feedback_query_group_ = 0;
    unsigned feedback_query_draw_ = 0;
    bool feedback_resolved_ = false;
    Buffer feedback_predicate_;
    static constexpr UINT tile_count = 16;
    static constexpr UINT tile_bytes = tile_count * sizeof(uint64_t);
    Buffer feedback_tiles_;
    uint64_t tile_group_ = 0;
    // Predict only whether recording damage will pay for itself. A writer
    // without flags invalidates tile_group_ after resolving the prior inputs.
    // Its next reader always uses the whole-image query or a full copy.
    struct TileWriter {
        uint64_t indices;
        int count;
        uint64_t group;
        bool consumed = false, hidden = false;
    };
    std::vector<std::pair<uint64_t, size_t>> tile_queries_;
    static constexpr size_t max_tile_writers = 64;
    // Unconsumed small meshes rarely pay for a pipeline switch. A hidden
    // group can also save the per-tile copies, even for small meshes.
    static constexpr int min_tile_writer_indices = 32 * 1024;
    std::vector<TileWriter> tile_writers_, previous_tile_writers_;
    bool tile_support_ = false;
    bool copy_predicated_snapshot(ColorTarget &target, ID3D12Resource *image);
    const bool match_feedback_layout_ = [] {
        const auto *value = std::getenv("DM_D3D12_MATCH_FEEDBACK_LAYOUT");
        return value && std::string_view(value) == "1";
    }();
    using FeedbackShape = std::tuple<D3D12_RESOURCE_DIMENSION, UINT64, UINT64, UINT, UINT16, UINT16,
                                     DXGI_FORMAT, UINT, UINT, D3D12_TEXTURE_LAYOUT, D3D12_RESOURCE_FLAGS>;
    std::multimap<FeedbackShape, ComPtr<ID3D12Resource>> feedback_in_use_, feedback_available_;
    struct IdleFeedback {
        decltype(feedback_available_)::node_type node;
        UINT64 bytes;
        uint64_t retired_at;
    };
    const bool retain_feedback_ = [] {
        const auto *value = std::getenv("DM_D3D12_RETAIN_FEEDBACK");
        return value && std::string_view(value) == "1";
    }();
    std::vector<IdleFeedback> idle_feedback_;
    UINT64 idle_feedback_bytes_ = 0;
    void retire_feedback();
    std::vector<ComPtr<ID3D12DescriptorHeap>> descriptors_;
    uint64_t fence_value_ = 0;
    const bool trace_dred_ = std::getenv("DM_D3D12_DRED") != nullptr;
    std::vector<DrawBreadcrumb> draw_breadcrumbs_;
    bool usable_ = true;
    bool segment_open_ = false;
    int64_t segment_started_ = 0;
    FrameTiming timing_;
    const bool measure_binding_cost_ = std::getenv("DM_D3D12_MEASURE_BINDING_COST") != nullptr;
    const bool measure_display_ = std::getenv("DM_D3D12_DISPLAY_TIMING") != nullptr;
    DXGI_FRAME_STATISTICS previous_display_{};
    unsigned display_samples_ = 0, display_refreshes_ = 0, display_repeats_ = 0;
    unsigned display_gaps_ = 0, display_errors_ = 0;
    uint64_t presented_frames_ = 0;
    uint64_t trace_frame_ = [] {
        const auto *value = std::getenv("DM_D3D12_TRACE_FRAME");
        return value ? std::strtoull(value, nullptr, 10) : uint64_t{0};
    }();
    uint64_t gpu_pass_frame_ = [] {
        const auto *value = std::getenv("DM_D3D12_GPU_PASS_FRAME");
        return value ? std::strtoull(value, nullptr, 10) : uint64_t{0};
    }();
    bool tracing_frame() const { return trace_frame_ == presented_frames_ + 1; }
};

Replay::Device::Device()
{
    if (const auto *diagnostics = std::getenv("DM_D3D12_DRED")) {
        const std::string_view mode(diagnostics);
        ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&settings)))) {
            if (mode != "pagefaults") settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            if (mode != "breadcrumbs") settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        }
    }
    if (std::getenv("DM_D3D12_DEBUG")) {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
            debug->EnableDebugLayer();
        else
            std::fputs("[nvn] Windows D3D12 debug layer is unavailable\n", stderr);
    }
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory_)), "CreateDXGIFactory1");
    device_ = create_device(factory_.Get());
    if (const auto *path = _wgetenv(L"DM_D3D12_PIPELINE_CACHE_FILE"); path && *path) {
        if (prefetch_mode_ >= 3) {
            texture_usage_ = std::make_unique<TextureUsage>();
            texture_usage_->open(path);
            // First draws can consume a whole burst before the worker can
            // refill evicted jobs. Spend the extra memory only on warm runs.
            // The optional headroom covers one medium image at the class limit.
            if (prefetch_mode_ >= 6 && texture_usage_->filtering())
                prefetch_limits_ = {(reserve_astc_space_ ? 68u : 64u) << 20, 256, 64u << 20};
            if (prefetch_mode_ == 7) {
                block_usage_ = std::make_unique<TextureUsage>();
                block_usage_->open(path, true);
            }
        }
        auto library = std::make_unique<GraphicsPipelineCache>(device_.Get(), path, factory_.Get());
        if (*library) {
            library->read_recipes();
            pipeline_library_ = std::move(library);
        }
    }
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    check(device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue");
    check(device_->CreateCommandAllocator(desc.Type, IID_PPV_ARGS(&allocator_)),
          "CreateCommandAllocator");
    check(device_->CreateCommandList(0, desc.Type, allocator_.Get(), nullptr, IID_PPV_ARGS(&list_.native())),
          "CreateCommandList");
    check(list_->Close(), "Close command list");
    check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence");
    const auto *progress = std::getenv("DM_D3D12_PREFIX_PROGRESS");
    if (progress && std::string_view(progress) == "1" && early_submission_.adaptive &&
        early_submission_.count == dense_submit_draws.size()) {
        if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&prefix_fence_))))
            prefix_fence_.Reset();
    }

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

    D3D12_DESCRIPTOR_HEAP_DESC null_target_desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
                                               D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    check(device_->CreateDescriptorHeap(&null_target_desc, IID_PPV_ARGS(&null_target_heap_)), "Create null RTV");
    D3D12_RENDER_TARGET_VIEW_DESC null_target{};
    null_target.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    null_target.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    device_->CreateRenderTargetView(nullptr, &null_target, null_target_heap_->GetCPUDescriptorHandleForHeapStart());
    if (retain_feedback_) idle_feedback_.reserve(64);
    const auto *retain_views = std::getenv("DM_D3D12_RETAIN_SAMPLED_VIEWS");
    if (retain_views && std::string_view(retain_views) == "1")
        retained_views_ = std::make_unique<RetainedViews>();
    if (place_targets_) {
        refill_target_heap_ = true;
        prefetch_worker_ = std::thread(&Device::prefetch_loop, this);
    }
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

bool Replay::Device::place_target(ColorTarget &target, const D3D12_RESOURCE_DESC &desc)
{
    if (!place_targets_ || !target.recycle_bytes || target.recycle_bytes > TargetPage::unit * page_units_ / 2)
        return false;
    if (!segment_open_ && (place_targets_ != 2 || desc.Flags != D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
        return false;
    const auto count = static_cast<size_t>(target.recycle_bytes / TargetPage::unit);
    if (!count || count * TargetPage::unit != target.recycle_bytes) return false;

    const auto mask = TargetPage::Mask{}.set() >> (TargetPage::units - count);
    size_t offset = 0;
    auto page = find_texture_page(target_pages_, page_units_, mask, offset);
    if (!page) {
        // Never wait for a heap allocation in the replay thread.
        ComPtr<ID3D12Heap> ready;
        {
            const std::lock_guard lock(prefetch_lock_);
            if (spare_count_) ready.Swap(spare_target_heaps_[--spare_count_]);
            if (place_targets_ == 2 && segment_open_) {
                refill_after_submit_ = true;
            } else if (!refill_target_heap_) {
                refill_target_heap_ = true;
                prefetch_ready_.notify_one();
            }
        }
        if (!ready) {
            ++timing_.target_fallbacks;
            return false;
        }
        page = std::make_shared<TargetPage>();
        page->heap = std::move(ready);
        target_pages_.push_back(page);
        ++timing_.target_heaps;
        offset = 0;
    }
    target.placement = std::make_shared<TargetRange>(page, mask << offset);
    check(device_->CreatePlacedResource(page->heap.Get(), offset * TargetPage::unit, &desc,
                                       target.state, nullptr, IID_PPV_ARGS(&target.gpu)),
          "Place NVN attachment");
    ++timing_.placed_targets;
    return true;
}

static void activate_target(ID3D12GraphicsCommandList *list, ID3D12Resource *resource)
{
    // A previous allocation may have occupied any part of the range.
    // The caller initializes every subresource immediately after activation.
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    barrier.Aliasing.pResourceAfter = resource;
    list->ResourceBarrier(1, &barrier);
}

static void validate_color_target(uint64_t serial, uint32_t width, uint32_t height,
                                  std::span<std::byte> rgba, uint32_t depth, uint32_t layers, unsigned levels)
{
    const uint32_t limit = depth ? D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION : D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!serial || !width || !height || width > limit || height > limit || depth > limit ||
        !layers || layers > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION ||
        !levels || levels > static_cast<unsigned>(std::bit_width(std::max({width, height, depth}))) ||
        ((depth || layers != 1 || levels != 1) && !rgba.empty()) ||
        (!rgba.empty() && rgba.size() != uint64_t(width) * height * 4))
        throw std::invalid_argument("Invalid NVN RGBA8 render target");
}

static DXGI_FORMAT linear_color_format(int format)
{
    return format == NVN_FORMAT_RGBA8 || format == NVN_FORMAT_RGBA8_SRGB
        ? DXGI_FORMAT_R8G8B8A8_UNORM : texture_format(format);
}

void Replay::Device::add_color_target(uint64_t serial, uint32_t width, uint32_t height,
                                      std::span<std::byte> rgba, int format, uint32_t depth, uint32_t layers,
                                      uint16_t levels)
{
    if (targets_.contains(serial) || textures_.contains(serial)) ++sampled_binding_epoch_;
    const auto start = timing_.now();
    validate_color_target(serial, width, height, rgba, depth, layers, levels);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = depth ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = static_cast<UINT16>(depth ? depth : layers);
    desc.MipLevels = levels;
    desc.SampleDesc.Count = 1;
    const bool rgba8 = format == NVN_FORMAT_RGBA8 || format == NVN_FORMAT_RGBA8_SRGB;
    const auto linear_format = linear_color_format(format);
    desc.Format = rgba8 ? DXGI_FORMAT_R8G8B8A8_TYPELESS : linear_format;
    // Typeless R32 allocations can make same-format feedback copies cheaper.
    // Keep all color views typed, including the view used for blits.
    if (match_feedback_layout_ && linear_format == DXGI_FORMAT_R32_FLOAT)
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const bool layered = depth || layers > 1;
    const bool recyclable = reuse_color_targets_ && (!layered || reuse_layers_) && rgba.empty();
    if (recyclable && !targets_.contains(serial)) {
        const auto reuse = [&](auto recycled, UINT64 &bytes) {
            if (recycled.empty()) return false;
            bytes -= recycled.mapped().recycle_bytes;
            auto &target = targets_.insert_or_assign(serial, std::move(recycled.mapped())).first->second;
            target.ready = target.touched = false;
            // Texture initialization can register a target between submissions.
            // Keep that registration across a failed recording and retry its clear.
            target.clear_on_submit = !segment_open_;
            if (segment_open_) {
                recycled_color_serials_.push_back(serial);
                clear_recycled_color(target);
            }
            ++timing_.target_reuses;
            timing_.target_cost += timing_.now() - start;
            return true;
        };
        if (layered) {
            if (reuse(idle_layers_.extract(LayerShape{width, height, linear_format, levels,
                                                     desc.DepthOrArraySize, depth != 0}), layer_bytes_)) return;
        } else if (reuse(available_color_targets_.extract(TargetShape{width, height, linear_format, levels}),
                         available_target_bytes_)) return;
    }
    ColorTarget target{};
    target.volume = depth != 0;
    target.rgba = rgba;
    target.format = linear_format;
    if (recyclable)
        target.recycle_bytes = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
    target.slices = desc.DepthOrArraySize;
    target.mips = levels;
    target.descriptor_stride = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    if (layered || !place_target(target, desc))
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                               D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                               IID_PPV_ARGS(&target.gpu)), "Create NVN color target");
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = target.slices * levels * (rgba8 ? 2 : 1);
    // One whole-mip RTV clears every slice on reuse, including untouched faces.
    if (layered && recyclable) heap_desc.NumDescriptors += levels;
    check(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&target.heap)), "Create RTV heap");
    D3D12_RENDER_TARGET_VIEW_DESC view{};
    view.ViewDimension = depth ? D3D12_RTV_DIMENSION_TEXTURE3D :
        layers > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DARRAY : D3D12_RTV_DIMENSION_TEXTURE2D;
    for (unsigned level = 0; level < levels; ++level) {
        const auto slices = depth ? std::max(1u, depth >> level) : layers;
        if (layered && recyclable) {
            if (depth) view.Texture3D = {level, 0, slices};
            else view.Texture2DArray = {level, 0, slices, 0};
            view.Format = linear_format;
            device_->CreateRenderTargetView(target.gpu.Get(), &view,
                target.descriptor(heap_desc.NumDescriptors - levels + level));
        }
        for (unsigned slice = 0; slice < slices; ++slice) {
            if (depth) view.Texture3D = {level, slice, 1};
            else if (layers > 1) view.Texture2DArray = {level, slice, 1, 0};
            else view.Texture2D = {level, 0};
            view.Format = linear_format;
            device_->CreateRenderTargetView(target.gpu.Get(), &view, target.view(slice, false, level));
            if (rgba8) {
                view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
                device_->CreateRenderTargetView(target.gpu.Get(), &view, target.view(slice, true, level));
            }
        }
    }
    uint64_t total_size;
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &target.footprint, nullptr, nullptr, &total_size);
    if (!rgba.empty())
        target.readback = buffer(total_size, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    auto &stored = targets_.insert_or_assign(serial, std::move(target)).first->second;
    if (stored.placement) {
        // A registration may precede the command list or even be retired
        // before first use. Activation follows the resource through the pool.
        stored.activation_pending = true;
        stored.clear_on_submit = !segment_open_;
        if (segment_open_) {
            recycled_color_serials_.push_back(serial);
            clear_recycled_color(stored);
        }
    }
    ++timing_.targets;
    timing_.target_cost += timing_.now() - start;
}

static D3D12_RESOURCE_DESC sampled_description(int format, uint32_t width, uint32_t height,
                                                uint16_t levels, uint32_t depth, uint32_t layers)
{
    const uint32_t limit = depth ? D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION : D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!width || !height || width > limit || height > limit || depth > limit ||
        !layers || layers > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION || (depth && astc_format(format)) ||
        !levels || levels > std::bit_width(std::max({width, height, depth})))
        throw std::invalid_argument("Invalid NVN texture registration");
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = depth ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = static_cast<UINT16>(depth ? depth : layers);
    desc.SampleDesc.Count = 1;
    desc.MipLevels = levels;
    desc.Format = texture_format(format);
    return desc;
}

bool Replay::Device::place_sampled(Texture &texture, const D3D12_RESOURCE_DESC &desc)
{
    // The graphics thread owns these pages. A private upload list can outlive
    // this segment and must never borrow its ranges.
    constexpr size_t units = (4u << 20) / TargetPage::unit;
    const auto info = device_->GetResourceAllocationInfo(0, 1, &desc);
    if (!info.SizeInBytes || info.SizeInBytes > (1u << 20) ||
        info.Alignment != TargetPage::unit || info.SizeInBytes % TargetPage::unit) return false;
    const size_t count = info.SizeInBytes / TargetPage::unit;
    const auto mask = TargetPage::Mask{}.set() >> (TargetPage::units - count);
    size_t offset = 0;
    auto page = find_texture_page(sampled_pages_, units, mask, offset);
    const bool fresh = !page;
    if (fresh) {
        page = std::make_shared<TargetPage>();
        D3D12_HEAP_DESC heap{};
        heap.SizeInBytes = units * TargetPage::unit;
        heap.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.Properties.CreationNodeMask = heap.Properties.VisibleNodeMask = 1;
        heap.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
        if (FAILED(device_->CreateHeap(&heap, IID_PPV_ARGS(&page->heap)))) return false;
        sampled_pages_.push_back(page);
        offset = 0;
    }
    if (FAILED(device_->CreatePlacedResource(page->heap.Get(), offset * TargetPage::unit, &desc,
            D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&texture.gpu)))) return false;
    texture.placement = std::make_shared<TargetRange>(page, mask << offset);
    activate_target(list_.Get(), texture.gpu.Get());
    if (timing_.trace_hitches)
        std::printf("[timing] Frame %llu placed sampled %ux%u offset %zu units %zu fresh %u\n",
                    (unsigned long long)presented_frames_ + 1, unsigned(desc.Width), unsigned(desc.Height),
                    offset, count, unsigned(fresh));
    return true;
}

Texture Replay::Device::create_texture(int format, uint32_t width, uint32_t height,
                                       uint16_t levels, uint32_t depth, uint32_t layers, bool foreground)
{
    const auto desc = sampled_description(format, width, height, levels, depth, layers);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    Texture texture;
    if (!(foreground && place_sampled_ && !depth && layers == 1 && place_sampled(texture, desc)))
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&texture.gpu)),
              "Create NVN sampled texture");
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &texture.footprint, &texture.rows,
                                  &texture.row_bytes, &texture.size);
    return texture;
}

void Replay::Device::add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width,
                                 uint32_t height, uint16_t levels, uint32_t depth, uint32_t layers)
{
    const auto start = timing_.now();
    if (!serial || textures_.contains(serial) || (handle && texture_handles_.contains(handle)))
        throw std::invalid_argument("Invalid NVN texture registration");
    auto texture = create_texture(format, width, height, levels, depth, layers, !handle && segment_open_);
    // Only preview programs resolve a texture handle to a private SRV heap.
    // Reflected draws copy views into shared descriptor pages.
    if (handle) {
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
        descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptors.NumDescriptors = 1;
        descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(device_->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&texture.heap)), "Create SRV heap");
        device_->CreateShaderResourceView(texture.gpu.Get(), nullptr,
                                          texture.heap->GetCPUDescriptorHandleForHeapStart());
    }
    texture.handle = handle;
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

UploadPage Replay::Device::make_input_page(size_t capacity)
{
    auto resource = buffer(capacity, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    const D3D12_RANGE no_read{};
    void *mapped;
    check(resource->Map(0, &no_read, &mapped), "Map retained geometry");
    return {std::move(resource), static_cast<std::byte *>(mapped), capacity, 0};
}

D3D12_GPU_VIRTUAL_ADDRESS Replay::Device::input_buffer(uint64_t address, uint64_t size)
{
    const bool sample = measure_input_cost_ && timing_.active && presented_frames_ % 16 == 0;
    const auto started = sample ? timing_.now() : 0;
    const auto next = shader_storage_.upper_bound(address);
    if (next != shader_storage_.begin()) {
        auto &[base, storage] = *std::prev(next);
        const auto offset = address - base;
        if (storage.shader_modified && offset < storage.guest.size() && size <= storage.guest.size() - offset) {
            if (storage.state != D3D12_RESOURCE_STATE_GENERIC_READ)
                transition(storage, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER);
            if (sample) {
                timing_.input_storage_cost += timing_.now() - started;
                ++timing_.input_storage_hits;
            }
            return storage.gpu->GetGPUVirtualAddress() + storage.prefix + offset;
        }
    }
    const auto storage_checked = sample ? timing_.now() : 0;
    if (sample) timing_.input_storage_cost += storage_checked - started;
    const auto key = std::pair{address, size};
    const auto *uploaded = vertex_uploads_.lookup(key);
    const auto lookup_complete = sample ? timing_.now() : 0;
    if (sample) timing_.input_lookup_cost += lookup_complete - storage_checked;
    if (uploaded) {
        if (sample) ++timing_.input_upload_hits;
        return *uploaded;
    }
    const auto bytes = guest_bytes(address, size);
    const auto validated = sample ? timing_.now() : 0;
    D3D12_GPU_VIRTUAL_ADDRESS gpu = 0;
    bool reused = false;
    if (watch_inputs_ && guest_access_.linear_unchanged && size >= (16u << 10) && size <= input_capacity) {
        if (!input_page_.resource) input_page_ = make_input_page(input_capacity);
        auto [it, fresh] = watched_inputs_.try_emplace(key);
        auto &input = it->second;
        const auto aligned = (size + 15) & ~uint64_t(15);
        if (fresh && aligned > input_page_.size - input_page_.used) {
            watched_inputs_.erase(it);
            input_full_ = true;
        } else {
            if (fresh) {
                input.offset = input_page_.used;
                input_page_.used += aligned;
            }
            // A guest update may invalidate a view while its draw is still
            // queued. Never overwrite a slice used in the current segment.
            if (input.segment != input_segment_) {
                reused = guest_access_.linear_unchanged(address, size, input.ticket);
                if (!reused) {
                    input.version = ++input_version_;
                    std::memcpy(input_page_.memory + input.offset, bytes.data(), size);
                    timing_.upload += size;
                }
                input.segment = input_segment_;
                gpu = input_page_.resource->GetGPUVirtualAddress() + input.offset;
            }
        }
    }
    if (!gpu) gpu = upload_bytes(bytes, false);
    vertex_uploads_.emplace(key, gpu);
    if (sample) {
        timing_.input_validate_cost += validated - lookup_complete;
        timing_.input_upload_cost += timing_.now() - validated;
        if (reused) ++timing_.input_upload_hits;
        else {
            timing_.input_upload_bytes += size;
            ++timing_.input_upload_misses;
        }
    }
    return gpu;
}

D3D12_VERTEX_BUFFER_VIEW Replay::Device::align_vertices(const NVNbufferRange &range, unsigned stride,
                                                        va_st attribute)
{
    const auto bytes = unsigned(nvn_fmt_bpb(attribute.fmt, nullptr, nullptr));
    const auto offset = unsigned(attribute.offset);
    if (!bytes || uint64_t(offset) + bytes > range.size || range.size > UINT_MAX ||
        stride > D3D12_REQ_MULTI_ELEMENT_STRUCTURE_SIZE_IN_BYTES)
        throw std::runtime_error("Invalid unaligned NVN vertex attribute");
    const auto count = stride ? 1 + (range.size - offset - bytes) / stride : 1;
    if (count > UINT_MAX / bytes)
        throw std::runtime_error("Aligned NVN vertex stream is too large");
    const auto data = guest_bytes(range.address, range.size);
    const auto size = static_cast<UINT>(count * bytes);
    const auto slice = reserve_upload(size, false);
    // Four-byte attributes are common at unaligned offsets. A constant
    // copy size lets ARM64 issue one unaligned load per vertex.
    if (bytes == 4) {
        for (size_t i = 0; i < count; ++i)
            std::memcpy(slice.memory + i * 4, data.data() + offset + i * stride, 4);
    } else {
        for (size_t i = 0; i < count; ++i)
            std::memcpy(slice.memory + i * bytes, data.data() + offset + i * stride, bytes);
    }
    return {slice.resource->GetGPUVirtualAddress() + slice.offset, size, stride ? bytes : 0u};
}

D3D12_VERTEX_BUFFER_VIEW Replay::Device::decode_packed_vertices(const NVNbufferRange &range, unsigned stride,
                                                              va_st attribute)
{
    const unsigned offset = attribute.offset;
    const unsigned format = attribute.fmt;
    if (uint64_t(offset) + sizeof(uint32_t) > range.size || range.size > UINT_MAX ||
        stride > D3D12_REQ_MULTI_ELEMENT_STRUCTURE_SIZE_IN_BYTES)
        throw std::runtime_error("Invalid NVN packed vertex stream");
    const auto count = stride ? 1 + (range.size - offset - sizeof(uint32_t)) / stride : 1;
    constexpr UINT unpacked_size = sizeof(float[4]);
    if (count > UINT_MAX / unpacked_size) throw std::runtime_error("NVN packed vertex stream is too large");
    const auto bytes = static_cast<UINT>(count * unpacked_size);
    const UINT output_stride = stride ? unpacked_size : 0;
    auto data = guest_bytes(range.address, range.size);
    // Each output byte is written once. Avoid reading write-combined memory
    // or copying an intermediate heap allocation for each new stream.
    UploadSlice slice{};
    PackedStream *pending = nullptr;
    const auto capacity = packed_capacity_;
    if (bytes >= 4096 && bytes <= capacity && data.size() <= capacity) {
        const auto key = std::tuple{range.address, range.size, stride, offset, format};
        if (const auto found = packed_streams_.find(key); found != packed_streams_.end()) {
            // Changed inputs take the transient path. Earlier draws may still
            // reference the retained bytes, even after an NVN buffer update.
            auto &stream = found->second;
            if (watch_inputs_ && data.size() >= (16u << 10) && guest_access_.linear_unchanged &&
                guest_access_.linear_unchanged(range.address, range.size, stream.ticket))
                return stream.view;
            if (std::memcmp(stream.source.data(), data.data(), data.size()) == 0)
                return stream.view;
            // A poll of changed bytes cannot certify the retained original.
            stream.ticket = 0;
        } else if (bytes <= capacity - packed_page_.used && data.size() <= capacity - packed_shadow_bytes_) {
            if (!packed_page_.resource) {
                auto resource = buffer(capacity, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
                const D3D12_RANGE no_read{};
                void *mapped;
                check(resource->Map(0, &no_read, &mapped), "Map retained packed vertices");
                packed_page_ = {std::move(resource), static_cast<std::byte *>(mapped), capacity, 0};
            }
            slice = {packed_page_.resource.Get(), packed_page_.used, packed_page_.memory + packed_page_.used, bytes};
            packed_page_.used += bytes;
            timing_.upload += bytes;
            PackedStream stream{};
            stream.source.assign(data.begin(), data.end());
            pending = &packed_streams_.emplace(key, std::move(stream)).first->second;
            packed_shadow_bytes_ += data.size();
            data = pending->source;
        } else {
            packed_full_ = true;
        }
    }
    if (!pending) slice = reserve_upload(bytes, false);
    if (format == NVN_FORMAT_RGBA8_I2F)
        unpack_rgba8_float<int8_t>(slice.memory, data.data() + offset, stride, count);
    else if (format == NVN_FORMAT_RGBA8_UI2F)
        unpack_rgba8_float<uint8_t>(slice.memory, data.data() + offset, stride, count);
    else
        unpack_rgb10a2_snorm(slice.memory, data.data() + offset, stride, count);
    const D3D12_VERTEX_BUFFER_VIEW view{slice.resource->GetGPUVirtualAddress() + slice.offset, bytes, output_stride};
    if (pending) pending->view = view;
    return view;
}

void Replay::Device::prepare_storage_ranges(const std::vector<GuestBinding> &bindings, const ReplayState &state)
{
    // A single draw can bind intersecting views in either order. Allocate
    // their union before emitting descriptors, keeping each view's own bounds.
    struct Range { uint64_t start, end, aligned; };
    std::vector<Range> ranges;
    for (const auto &entry : bindings) {
        const auto &b = entry.binding;
        if (b.kind != DMSH_VK_KIND_SBUF && b.kind != DMSH_VK_KIND_UBO_PTR) continue;
        const auto &r = b.kind == DMSH_VK_KIND_UBO_PTR ? state.uniform_buffers.at(entry.stage).at(b.reg)
                                                      : state.storage_buffers.at(entry.stage).at(b.reg);
        if (!r.address || !r.size) continue;
        if (r.size > UINT64_MAX - r.address) throw std::runtime_error("Invalid NVN storage extent");
        const auto align = entry.shader->ssbo_align;
        const auto prefix = align ? r.address & (align - 1) : 0;
        ranges.push_back({r.address, r.address + r.size, r.address - prefix});
    }
    if (ranges.empty()) return;
    std::ranges::sort(ranges, {}, &Range::start);
    size_t count = 0;
    for (const auto r : ranges) {
        if (count && r.start < ranges[count - 1].end) {
            auto &prior = ranges[count - 1];
            prior.end = std::max(prior.end, r.end);
            prior.aligned = std::min(prior.aligned, r.aligned);
        } else ranges[count++] = r;
    }
    ranges.resize(count);
    for (const auto &r : ranges) {
        auto it = shader_storage_.upper_bound(r.start);
        if (it != shader_storage_.begin()) {
            auto prev = std::prev(it);
            if (r.start - prev->first < prev->second.guest.size()) it = prev;
        }
        if (it == shader_storage_.end() || it->first >= r.end) continue;
        if (it->first <= r.start && r.end - it->first <= it->second.guest.size() &&
            it->first - it->second.prefix <= r.aligned) continue;
        // Read-only aliases can be rebuilt from the same guest bytes. Keep
        // the old resources alive for commands already recorded on this list.
        auto last = it;
        while (last != shader_storage_.end() && last->first < r.end && !last->second.shader_modified) ++last;
        if (last == shader_storage_.end() || last->first >= r.end) {
            for (; it != last; it = shader_storage_.erase(it)) {
                temporary_.push_back(std::move(it->second.gpu));
                if (it->second.upload) temporary_.push_back(std::move(it->second.upload));
            }
            continue;
        }
        if (tracing_frame())
            std::fprintf(stderr, "[nvn] Storage overlap %#llx..%#llx with %#llx size %zu\n",
                         r.start, r.end, last->first, last->second.guest.size());
        // Publish GPU writes before re-partitioning overlapping ranges.
        finish_segment();
        begin_segment();
        break;
    }
    for (const auto &r : ranges) {
        uint64_t offset;
        shader_storage(r.start, r.end - r.start, r.start - r.aligned, offset);
    }
}

bool Replay::Device::acquire_mapped_storage(Buffer &storage)
{
    if (!mapped_storage_.empty()) {
        auto &page = mapped_storage_.back();
        storage.gpu = std::move(page.gpu);
        storage.mapped_upload = page.data;
        mapped_storage_.pop_back();
        ++timing_.storage_reused;
        return true;
    }
    D3D12_FEATURE_DATA_ARCHITECTURE architecture{};
    if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &architecture, sizeof(architecture))) ||
        !architecture.UMA)
        return false;
    // Upload heaps cannot bind as UAVs. On UMA a custom L0 heap can
    // support both CPU writes and arbitrary GPU buffer transitions.
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_CUSTOM;
    heap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
    heap.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = storage_page_size;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> gpu;
    if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&gpu))))
        return false;
    const D3D12_RANGE no_read{};
    void *data = nullptr;
    if (FAILED(gpu->Map(0, &no_read, &data)) || !data) return false;
    storage.gpu = std::move(gpu);
    storage.mapped_upload = static_cast<std::byte *>(data);
    ++timing_.storage_created;
    return true;
}

Buffer &Replay::Device::shader_storage(uint64_t address, uint64_t size, uint64_t prefix, uint64_t &offset,
                                       Buffer *producer, uint64_t source_offset)
{
    const auto data = guest_bytes(address, size);
    if (address > UINT64_MAX - size) throw std::runtime_error("Invalid NVN shader storage range");
    const auto next = shader_storage_.upper_bound(address);
    if (next != shader_storage_.begin()) {
        auto &previous = *std::prev(next);
        const auto delta = address - previous.first;
        if (delta < previous.second.guest.size()) {
            if (size > previous.second.guest.size() - delta)
                throw std::runtime_error("Partially overlapping NVN shader storage ranges");
            if (previous.second.prefix + delta < prefix)
                throw std::runtime_error("Incompatible NVN storage alignment");
            offset = previous.second.prefix + delta - prefix;
            return previous.second;
        }
    }
    if (next != shader_storage_.end() && address + size > next->first)
        throw std::runtime_error("Partially overlapping NVN shader storage ranges");

    // Use the segment's mapped pages for small copies. Keep large transient
    // buffers out of the persistent page high-water mark.
    // The shader adds the low address bits back to its aligned descriptor.
    // Reserve those bytes on the GPU only. Adjacent guest ranges can share
    // an alignment unit and must never overwrite one another on readback.
    const auto capacity = size + prefix;
    const bool shared_upload = capacity <= storage_page_size;
    Buffer storage{};
    const auto started = timing_.now();
    if (try_mapped_storage_ && shared_upload && !producer) {
        if (acquire_mapped_storage(storage)) {
            // Fresh and fence-retired buffers start in COMMON. Only the CPU
            // snapshot is direct. GPU writes still use the normal readback.
            std::memcpy(storage.mapped_upload + prefix, data.data(), data.size());
            storage.guest = {reinterpret_cast<std::byte *>(address), data.size()};
            storage.prefix = prefix;
            ++timing_.storage_uploads;
            timing_.storage_cost += timing_.now() - started;
            offset = 0;
            return shader_storage_.emplace_hint(next, address, std::move(storage))->second;
        }
        try_mapped_storage_ = false;
    }
    if (pool_storage_ && shared_upload) {
        // Raw UAV bounds and all copies still use the exact guest size.
        if (small_storage_.empty()) {
            storage.state = D3D12_RESOURCE_STATE_COPY_DEST;
            storage.gpu = buffer(storage_page_size, D3D12_HEAP_TYPE_DEFAULT, storage.state,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            ++timing_.storage_created;
        } else {
            storage.gpu = std::move(small_storage_.back());
            small_storage_.pop_back();
            ++timing_.storage_reused;
        }
    } else if (const auto available = available_shader_storage_.find(capacity); available != available_shader_storage_.end()) {
        ++timing_.storage_reused;
        storage = std::move(available->second);
        available_shader_storage_.erase(available);
    } else {
        storage.state = D3D12_RESOURCE_STATE_COPY_DEST;
        ++timing_.storage_created;
        storage.gpu = buffer(capacity, D3D12_HEAP_TYPE_DEFAULT, storage.state,
                             D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        if (!shared_upload)
            storage.upload = buffer(capacity, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    }
    // The watch checks both guest address and extent. The GPU placement
    // must also match, and a previous shader write invalidates the copy.
    const bool watch = watch_inputs_ && guest_access_.linear_unchanged && !producer && size >= (1u << 20);
    if (!watch || storage.shader_modified || storage.prefix != prefix) storage.storage_ticket = 0;
    const bool reuse = watch && guest_access_.linear_unchanged(address, size, storage.storage_ticket);
    storage.guest = {reinterpret_cast<std::byte *>(address), data.size()};
    storage.prefix = prefix;
    storage.shader_modified = producer != nullptr;
    if (reuse) {
        // Only fence-retired buffers can carry a ticket. They have decayed
        // to COMMON and the first binding will select the required state.
        storage.state = D3D12_RESOURCE_STATE_COMMON;
        timing_.storage_cost += timing_.now() - started;
        offset = 0;
        return shader_storage_.emplace_hint(next, address, std::move(storage))->second;
    }
    // The first copy promotes a recycled buffer to COPY_DEST.
    storage.state = D3D12_RESOURCE_STATE_COPY_DEST;
    if (producer) {
        transition(*producer, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_->CopyBufferRegion(storage.gpu.Get(), prefix, producer->gpu.Get(), source_offset, size);
    } else if (shared_upload) {
        const auto [source, start] = stage_bytes(data, false);
        list_->CopyBufferRegion(storage.gpu.Get(), prefix, source, start, size);
    } else {
        void *mapped;
        D3D12_RANGE no_read{};
        check(storage.upload->Map(0, &no_read, &mapped), "Map shader storage upload");
        std::memcpy(mapped, data.data(), data.size());
        storage.upload->Unmap(0, nullptr);
        list_->CopyBufferRegion(storage.gpu.Get(), prefix, storage.upload.Get(), 0, size);
    }
    if (!producer) ++timing_.storage_uploads;
    timing_.storage_cost += timing_.now() - started;
    offset = 0;
    return shader_storage_.emplace_hint(next, address, std::move(storage))->second;
}

void Replay::Device::transition(Buffer &buffer, D3D12_RESOURCE_STATES state)
{
    if (buffer.state == state) return;
    transition(buffer.gpu.Get(), buffer.state, state);
    buffer.state = state;
}

void Replay::Device::transition(ColorTarget &target, D3D12_RESOURCE_STATES state)
{
    if (target.state == state) return;
    if (segment_open_ && !target.state_pending) {
        attachment_transitions_.emplace_back(&target, target.state);
        target.state_pending = true;
    }
    transition(target.gpu.Get(), target.state, state);
    target.state = state;
}

void Replay::Device::clear_depth_target(DepthTarget &target)
{
    transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const bool stencil = target.layout.target == DXGI_FORMAT_D24_UNORM_S8_UINT ||
                         target.layout.target == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    const auto flags = static_cast<D3D12_CLEAR_FLAGS>(D3D12_CLEAR_FLAG_DEPTH |
        (stencil ? D3D12_CLEAR_FLAG_STENCIL : 0));
    for (UINT mip = 0; mip < target.mips; ++mip)
        for (UINT slice = 0; slice < target.slices; ++slice)
            list_->ClearDepthStencilView(target.view(slice, false, mip), flags, 0.f, 0, 0, nullptr);
}

void Replay::Device::clear_recycled_color(ColorTarget &target)
{
    // Consume the pending activation only after successful submission.
    if (target.activation_pending) activate_target(list_.Get(), target.gpu.Get());
    transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
    constexpr float zero[4]{};
    const bool layered = target.volume || target.slices > 1;
    const UINT first = layered ? target.heap->GetDesc().NumDescriptors - target.mips : 0;
    for (UINT mip = 0; mip < target.mips; ++mip) {
        const auto rtv = layered ? target.descriptor(first + mip) : target.view(0, false, mip);
        list_->ClearRenderTargetView(rtv, zero, 0, nullptr);
    }
}

void Replay::Device::finish_attachment_states(bool submitted)
{
    exchanged_xyz_ = false;
    while (exchanged_) {
        auto &spare = feedback_spares_[--exchanged_];
        if (!submitted) exchange_feedback(*spare.target, exchanged_);
        spare.target = nullptr;
    }
    for (const auto &[target, initial] : attachment_transitions_) {
        if (!submitted) target->state = initial;
        target->state_pending = false;
    }
    attachment_transitions_.clear();
}

static void record_transition(ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
                              D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list->ResourceBarrier(1, &barrier);
}

void Replay::Device::transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                                D3D12_RESOURCE_STATES after)
{
    list_.record([resource, before, after](auto *list) { record_transition(list, resource, before, after); });
}

Buffer Replay::Device::initialized_uav(uint64_t size, std::span<const std::byte> data)
{
    Buffer result{};
    result.state = D3D12_RESOURCE_STATE_COPY_DEST;
    result.gpu = buffer(size, D3D12_HEAP_TYPE_DEFAULT, result.state, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    result.upload = buffer(data.size(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void *mapped = nullptr;
    D3D12_RANGE no_read{};
    check(result.upload->Map(0, &no_read, &mapped), "Map NVN physical writes initializer");
    std::memcpy(mapped, data.data(), data.size());
    result.upload->Unmap(0, nullptr);
    list_->CopyBufferRegion(result.gpu.Get(), 0, result.upload.Get(), 0, data.size());
    transition(result, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    return result;
}

void Replay::Device::bind_raw_uav(Buffer *storage, uint64_t offset, uint64_t bytes,
                                D3D12_CPU_DESCRIPTOR_HANDLE handle)
{
    D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R32_TYPELESS;
    view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    view.Buffer.FirstElement = offset / 4;
    view.Buffer.NumElements = storage ? static_cast<UINT>(bytes / 4) : 1;
    view.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    device_->CreateUnorderedAccessView(storage ? storage->gpu.Get() : nullptr, nullptr, &view, handle);
}

void Replay::Device::begin_physical_stores()
{
    // The Vulkan shader adds a host-dependent delta after finding its pool.
    // An identity row leaves the guest address intact for the write log.
    const std::array<uint64_t, 4> identity{0, UINT64_MAX, 0, 0};
    const std::array<uint32_t, 4> zero{};
    physical_map_ = initialized_uav(sizeof(identity), std::as_bytes(std::span(identity)));
    physical_flags_ = initialized_uav(sizeof(uint32_t), std::as_bytes(std::span(zero).first<1>()));
    physical_writes_ = initialized_uav(physical_store_bytes, std::as_bytes(std::span(zero)));
    physical_writes_.readback = buffer(physical_store_bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
}

void Replay::Device::commit_physical_stores()
{
    transition(physical_writes_, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->CopyBufferRegion(physical_writes_.readback.Get(), 0, physical_writes_.gpu.Get(), 0, physical_store_bytes);
    finish_segment();

    struct Write { uint32_t low, high, value, padding; };
    static_assert(sizeof(Write) == 16);
    constexpr auto capacity = physical_store_bytes / sizeof(Write) - 1;
    const auto address_of = [](const Write &write) { return uint64_t(write.high) << 32 | write.low; };
    D3D12_RANGE read{0, physical_store_bytes}, no_write{};
    void *mapped = nullptr;
    check(physical_writes_.readback->Map(0, &read, &mapped), "Map NVN physical write log");
    auto *entries = static_cast<const Write *>(mapped);
    const auto count = entries->low;
    if (count > capacity) {
        physical_writes_.readback->Unmap(0, &no_write);
        throw std::runtime_error("NVN physical write log overflow");
    }
    const std::span writes(entries + 1, count);
    for (const auto &write : writes) {
        const auto address = address_of(write);
        if (address % sizeof(write.value) || !guest_access_.writable || !guest_access_.writable(address, sizeof(write.value))) {
            physical_writes_.readback->Unmap(0, &no_write);
            throw std::runtime_error("Unwritable destination for NVN physical store");
        }
    }
    for (const auto &write : writes)
        std::memcpy(reinterpret_cast<void *>(address_of(write)), &write.value, sizeof(write.value));
    physical_writes_.readback->Unmap(0, &no_write);
    physical_map_ = physical_flags_ = physical_writes_ = {};
    begin_segment();
}

void Replay::Device::update_guest(uint64_t address, std::span<const std::byte> data)
{
    const auto bytes = data.size();
    auto *destination = reinterpret_cast<std::byte *>(address);
    // Draws snapshot the current uniform bytes into their own D3D12
    // upload ranges, so earlier commands retain their old values.
    std::memmove(destination, data.data(), bytes);
    // Keep an existing GPU alias current for later uniform reads
    // and for the storage readback at the segment fence.
    // Storage allocations are disjoint. Only the immediate predecessor
    // can overlap from below the destination address.
    auto it = shader_storage_.lower_bound(address);
    if (it != shader_storage_.begin()) --it;
    for (; it != shader_storage_.end() && it->first < address + bytes; ++it) {
        auto &[base, storage] = *it;
        const auto start = std::max(address, base);
        const auto end = std::min(address + bytes, base + storage.guest.size());
        if (start >= end) continue;
        const auto [upload, offset] = stage_bytes(std::span(destination + (start - address), end - start), false);
        storage.storage_ticket = 0;
        transition(storage, D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyBufferRegion(storage.gpu.Get(), storage.prefix + start - base, upload, offset, end - start);
    }
    invalidate_uploads(address, bytes);
}

void Replay::Device::invalidate_uploads(uint64_t address, uint64_t bytes)
{
    vertex_uploads_.invalidate(address, bytes);
    constant_uploads_.invalidate(address, bytes);
    packed_vertex_uploads_.invalidate(address, bytes);
}

void Replay::Device::copy(const p_copy_b2b &command)
{
    if (command.size == 0) return;
    if (buffers_.empty()) {
        if (!guest_access_.writable || !guest_access_.writable(command.dst, command.size))
            throw std::runtime_error("Unwritable NVN buffer copy destination");
        const auto data = guest_bytes(command.src, command.size);
        if (tracing_frame())
            std::fprintf(stderr, "[nvn] CopyBuffer %#llx -> %#llx size %llu, storage %zu, reports %zu, events %zu\n",
                         command.src, command.dst, command.size, shader_storage_.size(),
                         pending_timestamp_reports_.size(), pending_events_.size());
        // Only a GPU producer of the source requires a readback. Counter
        // and event publication must also precede an overlapping CPU store.
        const auto overlaps = [&](uint64_t base, uint64_t size, uint64_t address) {
            return base >= address ? base - address < command.size : address - base < size;
        };
        const auto touches = [&](uint64_t base, uint64_t size) {
            return overlaps(base, size, command.src) || overlaps(base, size, command.dst);
        };
        const bool storage = std::ranges::any_of(shader_storage_, [&](const auto &entry) {
            return entry.second.shader_modified && overlaps(entry.first, entry.second.guest.size(), command.src);
        });
        const bool counter = std::ranges::any_of(pending_timestamp_reports_, [&](uint64_t address) {
            return touches(address, sizeof(NVNcounterData));
        });
        const bool event = std::ranges::any_of(pending_events_, [&](const auto &signal) {
            return touches(reinterpret_cast<uint64_t>(signal.val), sizeof(uint32_t));
        });
        // Keep a disjoint GPU-written copy in the same alias map as dispatch
        // outputs. Uniform snapshots can then combine it with adjacent CPU
        // bytes, and the final fence publishes the exact destination range.
        if (split_storage_copy_ && storage && !counter && !event && !physical_map_.gpu &&
            !predicated_ && prefixes_submitted_ < normal_prefixes + recovery_splits_ &&
            command.size <= storage_page_size && !((command.src | command.dst | command.size) & 3) &&
            std::ranges::none_of(shader_storage_, [&](const auto &entry) {
                return overlaps(entry.first, entry.second.guest.size(), command.dst);
            })) {
            auto next = shader_storage_.upper_bound(command.src);
            if (next != shader_storage_.begin()) {
                auto &[base, producer] = *std::prev(next);
                const auto delta = command.src - base;
                if (producer.shader_modified && delta < producer.guest.size() &&
                    command.size <= producer.guest.size() - delta) {
                    uint64_t offset;
                    shader_storage(command.dst, command.size, 0, offset, &producer, producer.prefix + delta);
                    invalidate_uploads(command.dst, command.size);
                    // The same-list path produced incorrect lighting even with
                    // a UAV barrier. Order the consumer on the direct queue.
                    recovery_draw_ = 0;
                    submit_prefix();
                    if (tracing_frame()) std::fprintf(stderr, "[nvn] Submitted GPU storage copy\n");
                    return;
                }
            }
        }
        if (storage || counter || event) {
            if (tracing_frame())
                std::fprintf(stderr, "[nvn] Copy dependency storage %d counter %d event %d\n", storage, counter, event);
            finish_segment();
            std::memmove(reinterpret_cast<void *>(command.dst), data.data(), data.size());
            begin_segment();
        } else {
            update_guest(command.dst, data);
        }
        return;
    }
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
    if (buffers_.empty()) {
        if (!guest_access_.writable || !guest_access_.writable(command.addr, command.size))
            throw std::runtime_error("Unwritable NVN buffer clear destination");
        finish_segment();
        std::fill_n(reinterpret_cast<uint32_t *>(command.addr), command.size / sizeof(uint32_t), command.value);
        begin_segment();
        return;
    }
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

void Replay::Device::select_target(std::span<const std::byte> payload, ReplayState &state, PipelineScan *scan)
{
    constexpr size_t snapshot_offset = (sizeof(p_set_rt) + 7) & ~size_t(7);
    if (payload.size() < snapshot_offset)
        throw std::runtime_error("Missing NVN render target snapshot");
    const auto bindings = read_payload<p_set_rt>(payload.first(sizeof(p_set_rt)));
    auto snapshot = payload.subspan(snapshot_offset);
    if (bindings.n < 0 || bindings.n > static_cast<int>(state.colors.size()))
        throw std::runtime_error("Unsupported NVN render target binding");
    if (scan && !scan->targets) scan->targets = std::make_unique<PipelineScan::Targets>();
    state.colors = {};
    state.target_count = static_cast<unsigned>(bindings.n);
    for (unsigned i = 0; i < state.target_count; ++i) {
        if (!bindings.color[i]) continue;
        if (snapshot.size() < sizeof(tex_t) ||
            reinterpret_cast<const std::byte *>(bindings.color[i]) != snapshot.data())
            throw std::runtime_error("Invalid NVN render target snapshot");
        const auto image = read_payload<tex_t>(snapshot.first(sizeof(tex_t)));
        state.colors[i] = select_color(image, bindings.has_cview[i] ? &bindings.cview[i] : nullptr,
                                       scan ? &scan->targets->colors[i] : nullptr);
        snapshot = snapshot.subspan(sizeof(tex_t));
    }
    state.depth = {};
    if (bindings.depth) {
        if (snapshot.size() < sizeof(tex_t) ||
            reinterpret_cast<const std::byte *>(bindings.depth) != snapshot.data())
            throw std::runtime_error("Invalid NVN depth target snapshot");
        const auto image = read_payload<tex_t>(snapshot.first(sizeof(tex_t)));
        state.depth = select_depth(image, bindings.has_dview ? &bindings.dview : nullptr,
                                   scan ? &scan->targets->depth : nullptr);
    }
}

bool block_target_view(int storage, int view)
{
    if (storage < NVN_FORMAT_RGB_DXT1 || storage > NVN_FORMAT_BPTC_UFLOAT) return false;
    int w, h;
    const auto bytes = nvn_fmt_bpb(storage, &w, &h);
    return w == 4 && h == 4 && ((bytes == 8 && view == NVN_FORMAT_RGBA16UI) ||
                                (bytes == 16 && view == NVN_FORMAT_RGBA32UI));
}

// NVN can address one compressed block as an integer color texel. D3D12
// needs distinct RTV and BC resources. Copy through identical row pitches
// to preserve the encoded bits, including all slices of a volume.
void Replay::Device::transfer_blocks(ColorTarget &target, Texture &sampled, bool encode)
{
    const auto desc = sampled.gpu->GetDesc();
    const auto integer = target.gpu->GetDesc();
    const UINT count = desc.MipLevels * (target.volume ? 1 : desc.DepthOrArraySize);
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count);
    UINT64 size;
    device_->GetCopyableFootprints(&desc, 0, count, 0, layouts.data(), nullptr, nullptr, &size);
    auto packed = buffer(size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    const auto original = target.state;
    transition(target, encode ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_COPY_DEST);
    const auto state = encode ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
    transition(sampled.gpu.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, state);
    for (int pass = 0; pass < 2; ++pass) {
        const bool blocks = encode == (pass == 0);
        for (UINT i = 0; i < count; ++i) {
            D3D12_TEXTURE_COPY_LOCATION image{}, bytes{};
            image.pResource = blocks ? target.gpu.Get() : sampled.gpu.Get();
            image.SubresourceIndex = i;
            bytes.pResource = packed.Get();
            bytes.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            bytes.PlacedFootprint = layouts[i];
            if (blocks) {
                auto &layout = bytes.PlacedFootprint.Footprint;
                layout.Format = integer.Format;
                layout.Width = (layout.Width + 3) / 4;
                layout.Height = (layout.Height + 3) / 4;
                if (layout.Width != target.width(i % target.mips) || layout.Height != target.height(i % target.mips))
                    throw std::runtime_error("Incompatible NVN compressed target mip geometry");
            }
            if (!pass) list_->CopyTextureRegion(&bytes, 0, 0, 0, &image, nullptr);
            else list_->CopyTextureRegion(&image, 0, 0, 0, &bytes, nullptr);
        }
        if (!pass) transition(packed.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
    transition(sampled.gpu.Get(), state, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    transition(target, original);
    temporary_.push_back(std::move(packed));
    target.blocks_dirty = false;
}

Attachment Replay::Device::select_color(const tex_t &object, const view_t *view, ColorTarget *preview)
{
    const bool blocks = view && view->set_format && block_target_view(object.d.format, view->format);
    auto texture = object;
    if (blocks) {
        texture.d.format = view->format;
        texture.d.width = (object.d.width + 3) / 4;
        texture.d.height = (object.d.height + 3) / 4;
    }
    auto target = targets_.find(texture.serial);
    const auto format = texture.d.format;
    const bool volume = texture.d.target == NVN_TEXTURE_TARGET_3D;
    const bool array = texture.d.target == NVN_TEXTURE_TARGET_CUBEMAP ||
                       texture.d.target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY ||
                       texture.d.target == NVN_TEXTURE_TARGET_2D_ARRAY;
    const unsigned base_slices = volume ? texture.d.depth : array ? texture.L.layers : 1;
    const unsigned level = view && view->set_levels ? view->base_level : 0;
    const unsigned levels = std::max(1u, unsigned(texture.d.levels));
    const unsigned slices = volume ? std::max(1u, base_slices >> std::min(level, 31u)) : base_slices;
    const bool layer_view = view && view->set_layers;
    const unsigned slice = layer_view ? view->min_layer : 0;
    if (texture.magic != MAGIC('T', 'E', 'X', 0) || texture.d.samples > 1 ||
        !color_target_format(format) || !base_slices || level >= levels ||
        (view && view->set_levels && view->nlevels > 1) ||
        (layer_view && view->nlayers != 1) ||
        ((!layer_view && slices != 1) || slice >= slices) ||
        (target == targets_.end() && !volume && !array && texture.d.target != NVN_TEXTURE_TARGET_2D) ||
        (target != targets_.end() && (texture.d.width != target->second.footprint.Footprint.Width ||
                                     texture.d.height != target->second.footprint.Footprint.Height ||
                                     target->second.mips != levels)))
        throw std::runtime_error("Unregistered or incompatible NVN color target #" + std::to_string(texture.serial) +
            " format " + std::to_string(texture.d.format) + " target " + std::to_string(texture.d.target) +
            " " + std::to_string(texture.d.width) + "x" + std::to_string(texture.d.height) +
            " flags " + std::to_string(texture.d.flags) + " samples " + std::to_string(texture.d.samples) +
            " mip levels " + std::to_string(texture.d.levels));
    if (preview) {
        validate_color_target(texture.serial, texture.d.width, texture.d.height, {},
                              volume ? base_slices : 0, array ? base_slices : 1, levels);
        preview->footprint.Footprint.Width = texture.d.width;
        preview->footprint.Footprint.Height = texture.d.height;
        preview->format = target != targets_.end() ? target->second.format : linear_color_format(format);
    } else if (target == targets_.end()) {
        add_color_target(texture.serial, texture.d.width, texture.d.height, {}, format,
                         volume ? base_slices : 0, array ? base_slices : 1, static_cast<uint16_t>(levels));
        if (blocks) {
            auto &color = targets_.at(texture.serial);
            color.block_target = true;
            if (!textures_.contains(object.serial))
                add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height,
                            levels, volume ? base_slices : 0, array ? base_slices : 1);
            auto &sampled = textures_.at(object.serial);
            prepare_texture(sampled, object);
            transfer_blocks(color, sampled, false);
        } else if (const auto image = textures_.find(texture.serial);
            image != textures_.end() && (image->second.ready || image->second.uploaded)) {
            auto *source = image->second.gpu.Get();
            auto &color = targets_.at(texture.serial);
            transition(source, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(color, D3D12_RESOURCE_STATE_COPY_DEST);
            list_->CopyResource(color.gpu.Get(), source);
            transition(color, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
            color.mark_written();
        }
    }
    const auto view_format = view && view->set_format ? view->format : format;
    if (!preview && tracing_frame())
        std::fprintf(stderr, "[nvn] Set color #%llu %ux%u format %d mip %u slice %u\n",
                     static_cast<unsigned long long>(texture.serial), texture.d.width, texture.d.height,
                     format, level, slice);
    return {texture.serial, slice, level, view_format == NVN_FORMAT_RGBA8_SRGB};
}

Attachment Replay::Device::select_depth(const tex_t &texture, const view_t *view, DepthTarget *preview)
{
    const auto &d = texture.d;
    const auto layout = depth_format(d.format);
    const unsigned level = view && view->set_levels ? view->base_level : 0;
    const unsigned levels = std::max(1u, unsigned(d.levels));
    const auto max_levels = static_cast<unsigned>(std::bit_width(std::max(d.width, d.height)));
    const bool array = d.target == NVN_TEXTURE_TARGET_2D_ARRAY;
    const unsigned layers = array ? d.depth : 1;
    const unsigned slice = view && view->set_layers ? view->min_layer : 0;
    if (texture.magic != MAGIC('T', 'E', 'X', 0) || !texture.serial ||
        (!array && d.target != NVN_TEXTURE_TARGET_2D) || slice >= layers ||
        layers > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION ||
        d.samples > 1 || layout.resource == DXGI_FORMAT_UNKNOWN || level >= levels ||
        !d.width || !d.height || d.width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        d.height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || levels > max_levels ||
        (view && ((view->set_levels && view->nlevels > 1) ||
                  (view->set_layers && view->nlayers != 1) ||
                  (view->set_format && view->format != d.format) ||
                  (view->set_target && view->target != d.target && view->target != NVN_TEXTURE_TARGET_2D))))
        throw std::runtime_error("Unsupported NVN depth target format " + std::to_string(d.format) +
            " target " + std::to_string(d.target) + " " + std::to_string(d.width) + "x" + std::to_string(d.height) +
            " depth " + std::to_string(d.depth) + " samples " + std::to_string(d.samples) +
            " mip " + std::to_string(level) + "/" + std::to_string(levels) +
            (view ? " view levels " + std::to_string(view->nlevels) + " layers " + std::to_string(view->min_layer) +
                "/" + std::to_string(view->nlayers) + " format " + std::to_string(view->set_format ? view->format : -1) +
                " target " + std::to_string(view->set_target ? view->target : -1) : ""));
    if (preview) {
        preview->footprint.Footprint.Width = d.width;
        preview->footprint.Footprint.Height = d.height;
        preview->slices = layers;
        preview->layout = layout;
        return {texture.serial, slice, level, false};
    }
    if (depth_targets_.contains(texture.serial)) return {texture.serial, slice, level, false};
    DepthStorage key{reinterpret_cast<uintptr_t>(texture.mem), texture.L.size,
                     texture.mem && texture.L.size ? 0 : texture.serial,
                     d.format, d.flags, d.samples, d.pkg_block_h, d.width, d.height, d.depth,
                     d.levels, d.stride, texture.has_layout, {}};
    if (texture.has_layout) std::ranges::copy(texture.layout, key.layout.begin());
    const auto bind_depth = [&](DepthStorageMap::iterator backing) -> DepthTarget & {
        depth_targets_.emplace(texture.serial, backing);
        ++backing->second.references;
        if (textures_.contains(texture.serial)) ++sampled_binding_epoch_;
        return backing->second;
    };
    if (auto it = depth_storage_.find(key); it != depth_storage_.end()) {
        // No initial clear or placement activation for another view of live data.
        recycled_depth_serials_.push_back(texture.serial);
        bind_depth(it);
        ++timing_.depth_aliases;
        return {texture.serial, slice, level, false};
    }
    const auto started = timing_.now();

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = d.width;
    desc.Height = d.height;
    desc.DepthOrArraySize = static_cast<UINT16>(layers);
    desc.MipLevels = static_cast<UINT16>(levels);
    desc.SampleDesc.Count = 1;
    desc.Format = layout.resource;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    if (layers == 1 && reuse_depth_targets_ && segment_open_) {
        auto recycled = available_depth_targets_.extract(TargetShape{d.width, d.height, layout.resource, levels});
        if (!recycled.empty()) {
            available_target_bytes_ -= recycled.mapped().recycle_bytes;
            recycled_depth_serials_.push_back(texture.serial);
            auto &target = bind_depth(depth_storage_.emplace(key, std::move(recycled.mapped())).first);
            // DEPTH24 shares its physical DSV with DEPTH24_STENCIL8. Restore the
            // new guest layout and reset both physical planes before sampling.
            target.layout = layout;
            clear_depth_target(target);
            ++timing_.depth_reuses;
            timing_.depth_cost += timing_.now() - started;
            return {texture.serial, slice, level, false};
        }
    }
    DepthTarget target{};
    target.format = layout.resource;
    if (layers == 1 && reuse_depth_targets_)
        target.recycle_bytes = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
    target.layout = layout;
    target.state = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    target.mips = levels;
    target.slices = layers;
    target.footprint.Footprint.Width = d.width;
    target.footprint.Footprint.Height = d.height;
    target.descriptor_stride = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    if (!place_target(target, desc))
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_DEPTH_WRITE,
            nullptr, IID_PPV_ARGS(&target.gpu)), "Create NVN depth target");
    D3D12_DESCRIPTOR_HEAP_DESC descriptors{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2 * levels * layers, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    check(device_->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&target.heap)), "Create NVN DSV heap");
    for (unsigned layer = 0; layer < layers; ++layer) for (unsigned mip = 0; mip < levels; ++mip) {
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = layout.target;
        dsv.ViewDimension = layers > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DARRAY : D3D12_DSV_DIMENSION_TEXTURE2D;
        if (layers > 1) dsv.Texture2DArray = {mip, layer, 1};
        else dsv.Texture2D.MipSlice = mip;
        device_->CreateDepthStencilView(target.gpu.Get(), &dsv, target.view(layer, false, mip));
        dsv.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
        if (layout.target == DXGI_FORMAT_D24_UNORM_S8_UINT || layout.target == DXGI_FORMAT_D32_FLOAT_S8X24_UINT)
            dsv.Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;
        device_->CreateDepthStencilView(target.gpu.Get(), &dsv, target.read_only_view(layer, mip));
    }
    auto &stored = bind_depth(depth_storage_.emplace(key, std::move(target)).first);
    if (stored.placement) {
        recycled_depth_serials_.push_back(texture.serial);
        activate_target(list_.Get(), stored.gpu.Get());
        clear_depth_target(stored);
    }
    ++timing_.depth_allocations;
    timing_.depth_cost += timing_.now() - started;
    return {texture.serial, slice, level, false};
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
    const auto &view = clear.view;
    const auto &region = clear.r;
    if (clear.is_uint || clear.mask != D3D12_COLOR_WRITE_ENABLE_ALL ||
        (clear.has_view && ((view.set_levels && view.base_level) ||
                           (view.set_layers && view.min_layer) ||
                           (view.set_format && view.format != object.d.format))) ||
        region.zoffset || region.depth != 1)
        throw std::runtime_error("Unsupported NVN texture clear layout, format " +
                                 std::to_string(object.d.format) + ", mask " + std::to_string(clear.mask));
    // ClearTexture can be the first render-target use of this image.
    const auto attachment = select_color(object, clear.has_view ? &view : nullptr, nullptr);
    auto &target = targets_.at(attachment.serial);
    const auto &image = target.footprint.Footprint;
    const auto right = int64_t(region.xoffset) + region.width;
    const auto bottom = int64_t(region.yoffset) + region.height;
    if (region.xoffset < 0 || region.yoffset < 0 || region.width < 0 || region.height < 0 ||
        right > image.Width || bottom > image.Height)
        throw std::runtime_error("Invalid NVN texture clear region");
    if (!region.width || !region.height) return;
    const D3D12_RECT rectangle{region.xoffset, region.yoffset, static_cast<LONG>(right), static_cast<LONG>(bottom)};
    transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list_->ClearRenderTargetView(target.view(attachment.slice, attachment.srgb, attachment.level), clear.c.f, 1, &rectangle);
    target.mark_written(attachment.level + attachment.slice * target.mips);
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
    if (astc_format(object.d.format))
        throw std::runtime_error("GPU buffer copy to NVN ASTC is unavailable");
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
    transition(texture.gpu.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = packed.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = texture.footprint;
    dst.pResource = texture.gpu.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list_->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    transition(texture.gpu.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    texture.uploaded = true;
    temporary_.push_back(std::move(packed));
}

void Replay::Device::copy_guest_texture_buffer(std::span<const std::byte> payload, int64_t row_stride, bool upload)
{
    constexpr size_t offset = (sizeof(p_copy_b2t) + 7) & ~size_t{7};
    if (payload.size() != offset + sizeof(tex_t))
        throw std::runtime_error("Invalid NVN texture and buffer copy record");
    const auto copy = read_payload<p_copy_b2t>(payload.first(sizeof(p_copy_b2t)));
    if (reinterpret_cast<const std::byte *>(copy.tex) != payload.data() + offset)
        throw std::runtime_error("Invalid NVN texture and buffer copy snapshot");
    const auto object = read_payload<tex_t>(payload.subspan(offset));
    const auto &r = copy.r;
    const unsigned level = copy.has_view && copy.view.set_levels ? copy.view.base_level : 0;
    int block_width, block_height;
    const int texel_size = nvn_fmt_bpb(object.d.format, &block_width, &block_height);
    const auto extent = [](unsigned size, unsigned mip) { return std::max(1u, size >> std::min(mip, 31u)); };
    if (object.magic != MAGIC('T', 'E', 'X', 0) || !object.serial ||
        object.d.target != NVN_TEXTURE_TARGET_2D || object.d.samples > 1 || level >= object.d.levels ||
        (copy.flags & ~NVN_COPY_FLAGS_ENGINE_2D_BIT) || r.zoffset || r.depth < 0 || r.depth > 1 ||
        r.xoffset < 0 || r.yoffset < 0 || r.width < 0 || r.height < 0 ||
        int64_t(r.xoffset) + r.width > extent(object.d.width, level) ||
        int64_t(r.yoffset) + r.height > extent(object.d.height, level) ||
        (copy.has_view && ((copy.view.set_format && copy.view.format != object.d.format) ||
                           (copy.view.set_layers && copy.view.min_layer))) ||
        texel_size <= 0 || block_width != 1 || block_height != 1 ||
        depth_format(object.d.format).resource != DXGI_FORMAT_UNKNOWN)
        throw std::runtime_error("Unsupported NVN texture and buffer copy, format " +
            std::to_string(object.d.format) + " target " + std::to_string(object.d.target) +
            " mip " + std::to_string(level) + " flags " + std::to_string(copy.flags) +
            " region " + std::to_string(r.width) + "x" + std::to_string(r.height) + "x" + std::to_string(r.depth));
    if (!r.width || !r.height) return;

    const auto bytes = uint64_t(r.width) * texel_size;
    if (row_stride && (row_stride < static_cast<int64_t>(bytes) || row_stride % texel_size ||
                       uint64_t(row_stride) > (UINT64_MAX - bytes) / unsigned(r.height)))
        throw std::runtime_error("Invalid NVN texture and buffer copy row stride");
    const auto stride = row_stride ? uint64_t(row_stride) : bytes;
    const size_t span = stride * (unsigned(r.height) - 1) + bytes;
    const auto source_bytes = upload ? guest_bytes(copy.src, span) : std::span<const std::byte>{};
    if (!upload && (!guest_access_.writable || !guest_access_.writable(copy.src, span)))
        throw std::runtime_error("Unwritable NVN texture-to-buffer destination");

    ID3D12Resource *image;
    D3D12_RESOURCE_STATES before;
    if (auto live = targets_.find(object.serial); live != targets_.end()) {
        image = live->second.gpu.Get();
        before = live->second.state;
        if (upload) live->second.mark_written(level);
    } else {
        if (!textures_.contains(object.serial))
            add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height,
                        static_cast<uint16_t>(object.d.levels));
        auto &texture = textures_.at(object.serial);
        const bool whole_image = object.d.levels == 1 && !r.xoffset && !r.yoffset &&
            unsigned(r.width) == object.d.width && unsigned(r.height) == object.d.height;
        if (!upload || !whole_image) prepare_texture(texture, object);
        if (upload) texture.uploaded = texture.linear_checked = true;
        image = texture.gpu.Get();
        before = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    }

    auto desc = image->GetDesc();
    desc.Width = r.width;
    desc.Height = r.height;
    const auto storage_format = texture_storage_format(object.d.format);
    desc.MipLevels = 1;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 total = 0;
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &total);
    const D3D12_TEXTURE_COPY_LOCATION texture_location{image, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                                                       {.SubresourceIndex = level}};
    const D3D12_RANGE range{0, static_cast<SIZE_T>(total)}, no_write{};
    void *mapped = nullptr;
    if (upload) {
        auto staging = buffer(total, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        check(staging->Map(0, &no_write, &mapped), "Map NVN buffer-to-texture upload");
        auto *out = static_cast<std::byte *>(mapped) + footprint.Offset;
        for (unsigned y = 0; y < unsigned(r.height); ++y) {
            auto *row = out + y * uint64_t(footprint.Footprint.RowPitch);
            if (expanded_texture(storage_format))
                expand_texture_row(storage_format, row, source_bytes.data() + y * stride, r.width);
            else std::memcpy(row, source_bytes.data() + y * stride, bytes);
        }
        staging->Unmap(0, &range);
        const D3D12_TEXTURE_COPY_LOCATION buffer_location{staging.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
                                                          {.PlacedFootprint = footprint}};
        transition(image, before, D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyTextureRegion(&texture_location, r.xoffset, r.yoffset, 0, &buffer_location, nullptr);
        transition(image, D3D12_RESOURCE_STATE_COPY_DEST, before);
        temporary_.push_back(std::move(staging));
        return;
    }
    auto readback = buffer(total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    const D3D12_TEXTURE_COPY_LOCATION buffer_location{readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
                                                      {.PlacedFootprint = footprint}};
    const D3D12_BOX box{UINT(r.xoffset), UINT(r.yoffset), 0, UINT(r.xoffset + r.width), UINT(r.yoffset + r.height), 1};
    transition(image, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->CopyTextureRegion(&buffer_location, 0, 0, 0, &texture_location, &box);
    transition(image, D3D12_RESOURCE_STATE_COPY_SOURCE, before);
    // Publish before any following command can snapshot the destination from guest RAM.
    finish_segment();
    check(readback->Map(0, &range, &mapped), "Map NVN texture-to-buffer readback");
    auto *out = reinterpret_cast<std::byte *>(copy.src);
    const auto *in = static_cast<const std::byte *>(mapped) + footprint.Offset;
    for (unsigned y = 0; y < unsigned(r.height); ++y) {
        const auto *row = in + y * uint64_t(footprint.Footprint.RowPitch);
        if (expanded_texture(storage_format)) pack_texture_row(storage_format, out + y * stride, row, r.width);
        else std::memcpy(out + y * stride, row, bytes);
    }
    readback->Unmap(0, &no_write);
    begin_segment();
}

#ifdef NVN_D3D12_ASTC
bool Replay::Device::decode_astc_level(const tex_t &object, unsigned level, unsigned layer,
                                     const D3D12_SUBRESOURCE_FOOTPRINT &layout, uint8_t *mapped, bool background, unsigned helpers)
{
    auto &[astc_contexts_, astc_blocks_, astc_rgba_] = background ? background_decoder_ : decoder_;
    const bool trace = !background && timing_.trace_hitches;
    const auto format = object.d.format;
    int block_width, block_height;
    const auto block_bytes = nvn_fmt_bpb(format, &block_width, &block_height);
    if (block_bytes != 16) return false;
    const auto width = layout.Width, height = layout.Height;
    const auto block_pitch = ((width + block_width - 1) / block_width) * block_bytes;
    const auto block_rows = (height + block_height - 1) / block_height;
    const auto started = trace ? timing_.now() : 0;
    astc_blocks_.resize(size_t(block_pitch) * block_rows);
    if (nvn_deswizzle(&object.d, level, layer, object.mem, astc_blocks_.data(), block_pitch))
        return false;
    auto context = astc_contexts_.find(format);
    if (!background && warm_decoders_ && context == astc_contexts_.end()) {
        const std::lock_guard lock(decoder_lock_);
        // Leave an empty slot to tell a racing worker we no longer need it.
        auto [slot, inserted] = spare_decoders_.try_emplace(format, nullptr, astcenc_context_free);
        if (slot->second)
            context = astc_contexts_.emplace(format, std::move(slot->second)).first;
    }
    if (context == astc_contexts_.end()) {
        astcenc_config config{};
        const auto profile = format >= NVN_FORMAT_RGBA_ASTC_4x4_SRGB ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR;
        if (astcenc_config_init(profile, block_width, block_height, 1, ASTCENC_PRE_FASTEST,
                                ASTCENC_FLG_DECOMPRESS_ONLY, &config) != ASTCENC_SUCCESS)
            return false;
        astcenc_context *decoder = nullptr;
        if (astcenc_context_alloc(&config, astc_threads, &decoder) != ASTCENC_SUCCESS) return false;
        context = astc_contexts_.emplace(format, AstcContext(decoder, astcenc_context_free)).first;
        if (background && warm_decoders_) {
            // Never hold the handoff lock during allocation or destruction.
            bool needed;
            {
                const std::lock_guard lock(decoder_lock_);
                needed = !spare_decoders_.contains(format);
            }
            astcenc_context *spare = nullptr;
            if (needed && astcenc_context_alloc(&config, astc_threads, &spare) == ASTCENC_SUCCESS) {
                AstcContext ready(spare, astcenc_context_free);
                const std::lock_guard lock(decoder_lock_);
                spare_decoders_.try_emplace(format, std::move(ready));
            }
        }
    }

    const size_t pixel_pitch = size_t(width) * 4;
    astc_rgba_.resize(pixel_pitch * height);
    void *slice = astc_rgba_.data();
    astcenc_image image{width, height, 1, ASTCENC_TYPE_U8, &slice};
    constexpr astcenc_swizzle rgba{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    const auto prepared = trace ? timing_.now() : 0;
    auto *decoder = context->second.get();
    if (astcenc_decompress_reset(decoder) != ASTCENC_SUCCESS) return false;
    // The decoder distributes blocks to participating threads. The caller
    // can finish the entire image if no pool worker is available.
    std::atomic<unsigned> next_thread{0};
    std::atomic<bool> failed{false};
    auto decode = [&] {
        const unsigned index = next_thread.fetch_add(1, std::memory_order_relaxed);
        if (astcenc_decompress_image(decoder, astc_blocks_.data(), astc_blocks_.size(),
                                     &image, &rgba, index) != ASTCENC_SUCCESS)
            failed.store(true, std::memory_order_relaxed);
    };
    PTP_WORK work = nullptr;
    const unsigned participants = background ? 1 + helpers : astc_threads;
    if (participants > 1 && astc_blocks_.size() >= 4096 * 16) {
        work = CreateThreadpoolWork([](PTP_CALLBACK_INSTANCE, void *arg, PTP_WORK) {
            (*static_cast<decltype(decode) *>(arg))();
        }, &decode, nullptr);
        if (work)
            for (unsigned i = 1; i < participants; ++i) SubmitThreadpoolWork(work);
    }
    decode();
    if (work) {
        WaitForThreadpoolWorkCallbacks(work, TRUE);
        CloseThreadpoolWork(work);
    }
    if (failed.load(std::memory_order_relaxed)) return false;
    if (trace) {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        const auto ms = 1000.0 / frequency.QuadPart;
        const auto decode_ms = (timing_.now() - prepared) * ms;
        if (decode_ms >= 1.0)
            std::printf("[timing] Frame %llu ASTC %ux%u block %dx%d mip %u, prepare %.2f ms, decode %.2f ms\n",
                        static_cast<unsigned long long>(presented_frames_ + 1), width, height, block_width,
                        block_height, level, (prepared - started) * ms, decode_ms);
    }
    for (unsigned y = 0; y < height; ++y)
        std::memcpy(mapped + size_t(y) * layout.RowPitch, astc_rgba_.data() + y * pixel_pitch, pixel_pitch);
    return true;
}
#endif

ComPtr<ID3D12Resource> Replay::Device::stage_texture(Texture &texture, const tex_t &object,
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> &footprints, [[maybe_unused]] bool background,
    [[maybe_unused]] unsigned helpers)
{
    const auto desc = texture.gpu->GetDesc();
    const auto levels = desc.MipLevels;
    const auto layers = desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? 1u : desc.DepthOrArraySize;
    const auto subresources = levels * layers;
    footprints.resize(subresources);
    uint64_t upload_size;
    device_->GetCopyableFootprints(&desc, 0, subresources, 0, footprints.data(), nullptr, nullptr, &upload_size);
    const bool linear = object.d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET);
    const auto storage_format = texture_storage_format(object.d.format);
    const bool expand = expanded_texture(storage_format);
    const auto pixel_bytes = expand ? nvn_fmt_bpb(storage_format, nullptr, nullptr) : 0;
    const auto source_row = expand ? desc.Width * pixel_bytes : texture.row_bytes;
    const auto stride = nvn_tex_linear_stride(&object.d, &object.L, 0);
    if (!object.mem || levels != object.d.levels || (linear && (astc_format(object.d.format) ||
            desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ||
            subresources != 1 || stride < source_row ||
            (texture.rows - 1) * stride + source_row > object.L.size)))
        throw std::runtime_error("Invalid NVN CPU texture storage");
    // A worker upload can outlive this segment. Only synchronous copies
    // share the mapped pages that are recycled after the segment fence.
    constexpr size_t alignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    constexpr size_t padding = alignment - D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
    const bool shared = !background && pool_texture_uploads_ && upload_size &&
        upload_size <= texture_page_budget - padding &&
        texture_page_used_ <= texture_page_budget - padding - upload_size;
    ComPtr<ID3D12Resource> upload;
    void *memory;
    if (shared) {
        // reserve_upload returns 256-byte aligned slices. Each footprint
        // is already aligned relative to the start of the texture.
        const auto slice = reserve_upload(size_t(upload_size) + padding, false);
        texture_page_used_ += slice.capacity;
        upload = slice.resource;
        const auto base = (slice.offset + alignment - 1) & ~(alignment - 1);
        memory = slice.memory - slice.offset;
        for (auto &fp : footprints) fp.Offset += base;
    } else {
        upload = buffer(upload_size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE no_read{};
        check(upload->Map(0, &no_read, &memory), "Map NVN texture upload");
    }
    bool decoded = true;
    for (unsigned index = 0; index < subresources; ++index) {
        const auto level = index % levels, layer = index / levels;
        const auto &footprint = footprints[index];
        const auto pitch = footprint.Footprint.RowPitch;
        auto *data = static_cast<uint8_t *>(memory) + footprint.Offset;
#ifdef NVN_D3D12_ASTC
        if (astc_format(object.d.format)) {
            decoded = decode_astc_level(object, level, layer, footprint.Footprint, data, background, helpers);
            if (!decoded) break;
            continue;
        }
#endif
        if (expand) {
            const auto &shape = footprint.Footprint;
            const unsigned rows = shape.Height * shape.Depth;
            const size_t row_bytes = shape.Width * pixel_bytes;
            std::vector<uint8_t> scratch;
            if (!linear) {
                scratch.resize(row_bytes * rows);
                if (nvn_deswizzle(&object.d, level, layer, object.mem, scratch.data(), row_bytes)) {
                    decoded = false;
                    break;
                }
            }
            for (unsigned row = 0; row < rows; ++row)
                expand_texture_row(storage_format, data + row * size_t(pitch),
                    linear ? object.mem + row * stride : scratch.data() + row * row_bytes, shape.Width);
        } else if (linear) {
            for (unsigned row = 0; row < texture.rows; ++row)
                std::memcpy(data + row * size_t(pitch), object.mem + row * stride, texture.row_bytes);
        } else if (nvn_deswizzle(&object.d, level, layer, object.mem, data, pitch)) {
            decoded = false;
            break;
        }
    }
    if (!shared) upload->Unmap(0, nullptr);
    if (!decoded) throw std::runtime_error("Unsupported NVN block-linear texture");
    return upload;
}

void Replay::Device::retire_prefetch(std::shared_ptr<PreparedTexture> &job)
{
    if (!retire_prefetch_ || job->extra_bytes || !job->ready.load(std::memory_order_acquire)) return;
    const auto &d = job->object.d;
    const uint64_t area = uint64_t(d.width) * d.height;
    {
        const std::lock_guard lock(prefetch_lock_);
        if (discarded_count_ == discarded_textures_.size() || area > (12u << 20) - discarded_pixels_) return;
        discarded_pixels_ += area;
        discarded_textures_[discarded_count_++] = std::move(job);
    }
    prefetch_ready_.notify_one();
}

void Replay::Device::prefetch_texture(const tex_t &object)
{
#ifdef NVN_D3D12_ASTC
    const auto &d = object.d;
    const uint64_t pixels = uint64_t(d.width) * d.height;
    constexpr uint64_t large = large_pixels;
    const bool include_medium = prefetch_mode_ == 2;
    const bool extended = prefetch_mode_ >= 4;
    const bool compressed = d.format >= NVN_FORMAT_RGB_DXT1 && d.format <= NVN_FORMAT_BPTC_UFLOAT;
    const bool array = extended && d.target == NVN_TEXTURE_TARGET_2D_ARRAY &&
        (astc_format(d.format) || (prefetch_mode_ >= 5 && compressed));
    const bool bc = extended && d.target == NVN_TEXTURE_TARGET_2D && compressed;
    const bool small_blocks = (array || bc) && object.L.size < (bc ? (8u << 20) : (512u << 10));
    if (array || bc) {
        if ((small_blocks && (!block_usage_ || object.L.size < (128u << 10))) || object.L.size > (32u << 20) ||
            !object.L.layers || object.L.layers > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION) return;
    } else if (!astc_format(d.format) || d.target != NVN_TEXTURE_TARGET_2D ||
               pixels < (texture_usage_ ? (learn_small_astc_ ? 4096u : 65536u) : include_medium ? (1u << 20) : large) ||
               pixels > (6u << 20) || object.L.size > (8u << 20) || object.L.layers != 1) {
        return;
    }
    if (!object.serial || d.samples > 1 || !pixels ||
        (d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) ||
        d.width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || d.height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        !d.levels || d.levels > unsigned(std::bit_width(std::max(d.width, d.height))) ||
        !object.mem || !object.L.size ||
        !guest_access_.readable || textures_.contains(object.serial) || prepared_textures_.contains(object.serial) ||
        deferred_textures_.contains(object.serial) ||
        !guest_access_.readable(reinterpret_cast<uint64_t>(object.mem), object.L.size)) return;
    nvn_texlayout expected{};
    nvn_tex_layout(&d, &expected);
    if (expected.size != object.L.size || expected.layers != object.L.layers) return;
    // Learn before admission, even if the budget is full. A cold history
    // only tracks candidates until the first actual sample.
    if (small_blocks && (!block_usage_->select(object) || !block_usage_->filtering())) {
        if (timing_.trace_hitches && object.L.size >= (1u << 20))
            std::printf("[timing] Frame %llu unlearned block %llu, %llu bytes\n",
                        (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial,
                        (unsigned long long)object.L.size);
        return;
    }
    // Charge all layers, mip padding and the immutable source before admission.
    uint64_t extra_bytes = 0, staging = 0;
    bool defer_copy = false, block_spare = false;
    if (array || bc) {
        const auto desc = sampled_description(d.format, d.width, d.height, static_cast<uint16_t>(d.levels),
                                               0, object.L.layers);
        const auto budget = small_blocks ? block_budget : array_budget;
        const auto gpu = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
        if (gpu > budget || object.L.size > budget - gpu) return;
        device_->GetCopyableFootprints(&desc, 0, UINT(desc.MipLevels) * desc.DepthOrArraySize, 0,
                                       nullptr, nullptr, nullptr, &staging);
        if (staging > budget - gpu - object.L.size) return;
        extra_bytes = gpu + object.L.size + staging;
        auto remaining = budget;
        for (const auto &[serial, pending] : prepared_textures_)
            if (!pending->block_spare && pending->small_blocks == small_blocks && pending->extra_bytes)
                remaining -= pending->charge();
        // Earlier registrations can fill any shared budget before a later
        // large BC image arrives. Reserve one bounded slot outside that pool.
        // Never recycle it while a worker may still be writing the result.
        if (extra_bytes > remaining && block_spare_enabled_ && bc && small_blocks &&
            object.L.size >= (4u << 20) && extra_bytes <= (24u << 20)) {
            auto old = std::ranges::find_if(prepared_textures_,
                [](const auto &entry) { return entry.second->block_spare && !entry.second->medium_spare; });
            if (old == prepared_textures_.end()) {
                block_spare = true;
            } else if (old->second->ready.load(std::memory_order_acquire) ||
                       old->second->failed.load(std::memory_order_relaxed)) {
                prepared_textures_.erase(old);
                block_spare = true;
            }
        }
        if (extra_bytes > remaining && block_window_ && bc && small_blocks &&
            object.L.size >= (1u << 20) && object.L.size < (4u << 20))
            block_spare = reserve_block_window(extra_bytes);
        if (extra_bytes > remaining && !block_spare) {
            if (timing_.trace_hitches && small_blocks && object.L.size >= (1u << 20))
                std::printf("[timing] Frame %llu block pressure %llu, need %llu available %llu\n",
                            (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial,
                            (unsigned long long)extra_bytes, (unsigned long long)remaining);
            // A burst can fill the pool before earlier uploads retire.
            // Keep only the immutable input within the existing deferred cap.
            const auto *mode = std::getenv("DM_D3D12_PREFETCH_ARRAY_COPIES");
            const bool eligible = array ? object.L.layers > 1 &&
                UINT(d.levels) * object.L.layers >= 128 : bc && mode && std::string_view(mode) == "2";
            if (!eligible || !texture_usage_ || prefetch_mode_ < 5 || !mode ||
                !reserve_deferred(object.L.size)) return;
            defer_copy = true;
        }
    }
    // A history learned in one scene says nothing about first use in another.
    // Allow new medium and large images to occupy spare slots, but never at
    // the expense of a learned image or a pending refill.
    const bool speculative = !extra_bytes && texture_usage_ && !texture_usage_->select(object);
    const bool admit_smaller = reserve_astc_space_ && texture_usage_ && texture_usage_->filtering();
    if (speculative && pixels < (admit_smaller ? (1u << 18) : (1u << 20))) return;
    if (!extra_bytes && pixels < 65536) {
        // Tiny ASTC decodes still pay per-image setup costs. Admit only
        // previously sampled images. Bound job overhead separately because
        // the medium pixel budget alone would allow thousands of them.
        const auto tiny = [](const auto &entry) {
            const auto &job = *entry.second;
            return !job.extra_bytes && uint64_t(job.object.d.width) * job.object.d.height < 65536;
        };
        if (std::ranges::count_if(prepared_textures_, tiny) +
            std::ranges::count_if(deferred_textures_, tiny) >= 128) return;
    }
    const bool other_pending = speculative && pixels < large && !deferred_textures_.empty();
    // Match refill_prefetch's accounting. Deferred arrays and block images
    // have independent byte budgets and cannot consume medium ASTC pixels.
    if (other_pending && (!independent_prefetch_ || std::ranges::any_of(deferred_textures_,
            [](const auto &entry) { return !entry.second->extra_bytes && !entry.second->speculative; }))) return;
    const auto start = timing_.now();
    // Keep smaller streaming assets from evicting expensive large decodes.
    // Charge the smaller class by base pixels to bound its staging memory.
    const bool small = pixels < large;
    uint64_t cost = extra_bytes ? 0 : small ? pixels : 1;
    const auto charge = [small](const auto &entry) -> uint64_t {
        if (entry.second->extra_bytes) return 0;
        const auto &desc = entry.second->object.d;
        const uint64_t area = uint64_t(desc.width) * desc.height;
        if ((area < large) != small) return 0;
        return small ? entry.second->medium_charge(area) : 1;
    };
    for (const auto &entry : prepared_textures_) cost += charge(entry);
    const uint64_t budget = small ? prefetch_limits_.medium_pixels : 8;
    if (cost > budget && texture_usage_ && texture_usage_->filtering()) {
        // Retire unproven snapshots first, in registration serial order.
        for (auto it = prepared_textures_.begin(); cost > budget && it != prepared_textures_.end();) {
            const auto amount = charge(*it);
            if (amount && it->second->speculative) {
                cost -= amount;
                // Small speculative images cost less to decode on first use.
                // Limit repeat work if the same source keeps losing its slot.
                const auto &prior = *it->second;
                const bool exhausted = reserve_astc_space_ && prior.speculative_refills >= 2 &&
                    uint64_t(prior.object.d.width) * prior.object.d.height < (1u << 20);
                if (independent_prefetch_ && small && !exhausted && reserve_deferred(prior.snapshot->size())) {
                    // Do not reuse the live worker's output. Its input is immutable.
                    auto retry = std::make_shared<PreparedTexture>();
                    retry->object = it->second->object;
                    retry->snapshot = it->second->snapshot;
                    retry->release_staging = retry->speculative = true;
                    deferred_textures_.emplace(it->first, retry);
                    deferred_bytes_ += retry->snapshot->size();
                    if (reserve_astc_space_) retry->speculative_refills = uint8_t(std::min(2, prior.speculative_refills + 1));
                    refill_pending_ = true;
                }
                retire_prefetch(it->second);
                it = prepared_textures_.erase(it);
            } else {
                ++it;
            }
        }
        if (cost > budget && speculative) return;
    }
    // Only the registering thread reads guest storage. Discard speculative
    // uploads if the underlying bytes change before the first sample.
    auto job = std::make_shared<PreparedTexture>();
    job->speculative = speculative;
    // Medium ASTC jobs can lose their slot before first use. Once the pool
    // is half full, mode 3 trades private copy work for earlier refills.
    job->block_spare = block_spare;
    job->medium_spare = block_spare && object.L.size < (4u << 20);
    job->release_staging = block_spare || (!extra_bytes && small && (cost >= budget / 2 || independent_prefetch_));
    job->small_blocks = small_blocks;
    job->extra_bytes = extra_bytes;
    job->staging_bytes = staging;
    const bool reuse = spare_snapshot_ && spare_snapshot_->size() == object.L.size;
    if (reuse) {
        job->snapshot = std::move(spare_snapshot_);
        snapshot_serial_ = 0;
        if (retired_bc_.gpu && !defer_copy && !std::memcmp(&d, &snapshot_desc_, sizeof(d)) &&
            !std::memcmp(job->snapshot->data(), object.mem, object.L.size)) {
            // Publish through the ordinary first-use validation path. A
            // guest write after registration still invalidates the result.
            job->object = object;
            job->object.mem = job->snapshot->data();
            job->object.pool = nullptr;
            job->texture = std::move(retired_bc_);
            job->copy_complete = true;
            job->ready.store(true, std::memory_order_release);
            prepared_textures_.emplace(object.serial, job);
            if (timing_.trace_hitches)
                std::printf("[timing] Frame %llu matched retired BC image %llu, ticks %lld\n",
                            (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial,
                            (long long)(timing_.now() - start));
            return;
        }
        retired_bc_ = {};
        std::memcpy(job->snapshot->data(), object.mem, object.L.size);
    } else {
        job->snapshot = std::make_shared<std::vector<uint8_t>>(object.mem, object.mem + object.L.size);
    }
    job->object = object;
    job->object.mem = job->snapshot->data();
    job->object.pool = nullptr;
    if (defer_copy) {
        deferred_textures_.emplace(object.serial, job);
        deferred_bytes_ += job->snapshot->size();
        refill_pending_ = true;
        return;
    }
    if (!prefetch_worker_.joinable()) prefetch_worker_ = std::thread(&Device::prefetch_loop, this);
    for (auto it = prepared_textures_.begin(); cost > budget && it != prepared_textures_.end();) {
        if (const auto amount = charge(*it)) {
            cost -= amount;
            if (texture_usage_ && texture_usage_->filtering() && small) {
                // A burst can exceed the decoded budget before its first draw.
                // Retain only the immutable source, even if the worker is busy.
                auto pending = std::make_shared<PreparedTexture>();
                pending->object = it->second->object;
                pending->release_staging = true;
                pending->snapshot = it->second->snapshot;
                while (!deferred_textures_.empty() && !reserve_deferred(pending->snapshot->size()))
                    forget_deferred(deferred_textures_.begin()->first);
                deferred_textures_.emplace(it->first, pending);
                deferred_bytes_ += pending->snapshot->size();
            }
            retire_prefetch(it->second);
            it = prepared_textures_.erase(it);
        } else {
            ++it;
        }
    }
    enqueue_prefetch(job);
    if (timing_.trace_hitches)
        std::printf("[timing] Frame %llu queued texture %llu, ticks %lld, %ux%u, %llu bytes, reused %u\n",
                    static_cast<unsigned long long>(presented_frames_ + 1),
                    static_cast<unsigned long long>(object.serial), static_cast<long long>(timing_.now() - start),
                    unsigned(d.width), unsigned(d.height), static_cast<unsigned long long>(object.L.size),
                    unsigned(reuse));
#else
    (void)object;
#endif
}

void Replay::Device::enqueue_prefetch(const std::shared_ptr<PreparedTexture> &job)
{
    {
        const std::lock_guard lock(prefetch_lock_);
        std::erase_if(prefetch_queue_, [](const auto &item) { return item.expired(); });
        if (prefetch_queue_.size() == prefetch_queue_.capacity())
            prefetch_queue_.reserve(2 * prefetch_queue_.size() + 1);
        prepared_textures_.emplace(job->object.serial, job);
        prefetch_queue_.push_back(job);
    }
    prefetch_ready_.notify_one();
}

void Replay::Device::refill_prefetch()
{
    if (deferred_textures_.empty()) return;
    auto array_space = array_budget, block_space = block_budget;
    uint64_t space = prefetch_limits_.medium_pixels;
    uint64_t pending_release = 0;
    for (const auto &[serial, job] : prepared_textures_) {
        if (job->extra_bytes) {
            if (!job->block_spare) (job->small_blocks ? block_space : array_space) -= job->charge();
            continue;
        }
        const auto &d = job->object.d;
        const auto area = uint64_t(d.width) * d.height;
        if (area < large_pixels) {
            // Count only pending copies as potential space. Actual admission
            // always uses the completed-fence charge below.
            if (job->ready.load(std::memory_order_acquire)) {
                space -= job->medium_charge(area);
            } else {
                space -= area;
                if (reserve_astc_space_ && job->release_staging && !job->failed.load(std::memory_order_relaxed))
                    pending_release += area / 2;
            }
        }
    }
    for (auto it = deferred_textures_.begin(); it != deferred_textures_.end();) {
        const auto &job = it->second;
        if (job->speculative) {
            ++it;
            continue;
        }
        const auto &d = job->object.d;
        const auto area = uint64_t(d.width) * d.height;
        auto &available = job->small_blocks ? block_space : job->extra_bytes ? array_space : space;
        const auto needed = job->extra_bytes ? job->extra_bytes : area;
        if (needed > available) {
            ++it;
            continue;
        }
        enqueue_prefetch(job);
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu resumed texture %llu\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        static_cast<unsigned long long>(it->first));
        available -= needed;
        deferred_bytes_ -= job->snapshot->size();
        it = deferred_textures_.erase(it);
    }
    // Prefer the current registration burst once known work has been admitted.
    if (!independent_prefetch_) return;
    for (auto it = deferred_textures_.end(); it != deferred_textures_.begin() && space;) {
        --it;
        const auto &job = it->second;
        if (!job->speculative) continue;
        const auto &d = job->object.d;
        const auto area = uint64_t(d.width) * d.height;
        if (area > space) {
            // Incremental releases can otherwise feed smaller, older jobs
            // indefinitely. Do not wait for the worker or delay learned jobs.
            if (area - space <= pending_release) break;
            continue;
        }
        enqueue_prefetch(job);
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu resumed speculative ASTC %llu\n",
                        (unsigned long long)presented_frames_ + 1, (unsigned long long)it->first);
        space -= area;
        deferred_bytes_ -= job->snapshot->size();
        it = deferred_textures_.erase(it);
    }
}

static void record_texture_upload(ID3D12GraphicsCommandList *list, ID3D12Resource *gpu, ID3D12Resource *upload,
                                  std::span<const D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints)
{
    const auto subresources = footprints.size();
    D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
    source.pResource = upload;
    source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.pResource = gpu;
    record_transition(list, destination.pResource, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    for (UINT index = 0; index < subresources; ++index) {
        source.PlacedFootprint = footprints[index];
        destination.SubresourceIndex = index;
        list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    }
    record_transition(list, destination.pResource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
}

void Replay::Device::prefetch_loop()
{
    // A separate queue and fence keep speculative uploads independent of
    // guest command submission, readbacks and the presentation fence.
    ComPtr<ID3D12CommandQueue> copies;
    ComPtr<ID3D12Fence> completed;
    uint64_t next_copy = 0;
    const auto *copy_mode = std::getenv("DM_D3D12_PREFETCH_ARRAY_COPIES");
    const bool copy_images = copy_mode && std::string_view(copy_mode) == "2";
    const bool recover_space = copy_mode && std::string_view(copy_mode) == "3";
    unsigned helper_limit = 0;
    size_t burst_remaining = 0;
#ifdef NVN_D3D12_ASTC
    if (const char *option = std::getenv("DM_D3D12_ASTC_HELPERS");
        option && option[0] >= '1' && unsigned(option[0] - '0') < astc_threads && !option[1])
        helper_limit = unsigned(option[0] - '0');
#endif
    if (prefetch_mode_ >= 5 && copy_mode) {
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&completed))) ||
            FAILED(device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&copies))))
            copies.Reset();
    }
    for (;;) {
        std::shared_ptr<PreparedTexture> job;
        unsigned helpers = 0;
        {
            std::unique_lock lock(prefetch_lock_);
            prefetch_ready_.wait(lock, [this] {
                return stopping_ || retiring_ || discarded_count_ || refill_target_heap_ || !prefetch_queue_.empty();
            });
            if (stopping_) return;
            if (retiring_) {
                // While retiring_ is set the producer never touches either vector.
                lock.unlock();
                retired_commands_.clear();
                retired_resources_.clear();
                lock.lock();
                retiring_ = false;
                continue;
            }
            if (discarded_count_) {
                // Drop the last reference outside the lock. A deferred job
                // may still own the same immutable source snapshot.
                job = std::move(discarded_textures_[--discarded_count_]);
                const auto &d = job->object.d;
                discarded_pixels_ -= uint64_t(d.width) * d.height;
                lock.unlock();
                continue;
            }
            if (refill_target_heap_ && prefetch_queue_.empty()) {
                lock.unlock();
                D3D12_HEAP_DESC desc{};
                desc.SizeInBytes = page_units_ * TargetPage::unit;
                desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                desc.Properties.CreationNodeMask = desc.Properties.VisibleNodeMask = 1;
                desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES;
                // Placement activates and explicitly clears every mip and
                // physical plane before any guest command can use it.
                if (place_targets_ == 2) desc.Flags |= D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
                ComPtr<ID3D12Heap> heap;
                const auto result = device_->CreateHeap(&desc, IID_PPV_ARGS(&heap));
                lock.lock();
                if (SUCCEEDED(result)) spare_target_heaps_[spare_count_++] = std::move(heap);
                // Recheck pending uploads and shutdown between allocations.
                refill_target_heap_ = SUCCEEDED(result) && spare_count_ < spare_limit_;
                continue;
            }
            job = prefetch_queue_.front().lock();
            // Only borrow pool threads for known large images in a backlog.
            // The worker joins all helpers before publishing this image.
            if (prefetch_queue_.size() >= 4) burst_remaining = prefetch_queue_.size();
            // Finish the tail of the burst at the same decode rate. Expired
            // entries can disappear at enqueue, so cap the count to live slots.
            burst_remaining = std::min(burst_remaining, prefetch_queue_.size());
            if (burst_remaining) {
                --burst_remaining;
                if (job && !job->speculative &&
                    uint64_t(job->object.d.width) * job->object.d.height >= (1u << 20))
                    helpers = helper_limit;
            }
            prefetch_queue_.erase(prefetch_queue_.begin());
        }
        if (!job) continue;
        try {
            const auto &d = job->object.d;
            auto texture = create_texture(d.format, d.width, d.height, static_cast<uint16_t>(d.levels),
                                          0, job->object.L.layers);
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
            job->upload = stage_texture(texture, job->object, footprints, true, helpers);
            // One copy per layer per mip can dominate first use. Record only
            // against private resources. The foreground still validates the
            // entire snapshot before making the result visible to the guest.
            // A group of single-layer images can also stall the consuming
            // submission. Only queue those copies when a private queue is
            // available. Early staging release can free space for pending images.
            const bool array_list = job->object.L.layers > 1 && footprints.size() >= 128;
            const bool image_copy = copies && (!job->speculative || independent_prefetch_) &&
                                    d.target == NVN_TEXTURE_TARGET_2D &&
                                    (copy_images || (recover_space && job->release_staging));
            if (prefetch_mode_ >= 5 && (array_list || image_copy)) {
                auto &cmd = job->commands;
                check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&cmd.allocator)),
                      "Create texture upload allocator");
                check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, cmd.allocator.Get(), nullptr,
                                                 IID_PPV_ARGS(&cmd.list)), "Create texture upload list");
                record_texture_upload(cmd.list.Get(), texture.gpu.Get(), job->upload.Get(), footprints);
                check(cmd.list->Close(), "Close texture upload list");
                if (copies) {
                    // Keep both resources alive even if the guest invalidates
                    // this job while the GPU is copying. Never wait on first use.
                    ID3D12CommandList *list = cmd.list.Get();
                    copies->ExecuteCommandLists(1, &list);
                    check(copies->Signal(completed.Get(), ++next_copy), "Signal private texture upload");
                    check(completed->SetEventOnCompletion(next_copy, nullptr), "Wait for private texture upload");
                    check(device_->GetDeviceRemovedReason(), "Complete private texture upload");
                    cmd = {};
                    job->upload.Reset();
                    job->copy_complete = true;
                }
            }
            job->texture = std::move(texture);
            job->ready.store(true, std::memory_order_release);
            if (job->copy_complete || (reserve_astc_space_ && job->release_staging))
                refill_pending_ = true;
        } catch (const std::exception &) {
            // Leave the job unpublished so the normal draw path handles it.
            if (job->block_spare || (reserve_astc_space_ && job->release_staging)) {
                job->failed.store(true, std::memory_order_relaxed);
                refill_pending_ = true;
            }
        }
    }
}

void Replay::Device::consume_prefetch(const tex_t &object)
{
    auto prepared = prepared_textures_.extract(object.serial);
    if (prepared.empty()) return;
    refill_pending_ = true;
    auto &job = *prepared.mapped();
    const bool ready = job.ready.load(std::memory_order_acquire);
    const bool valid = ready && object.mem &&
        object.L.layers == job.object.L.layers &&
        object.L.size == job.snapshot->size() &&
        !std::memcmp(&object.d, &job.object.d, sizeof(object.d)) &&
        !std::memcmp(object.mem, job.snapshot->data(), job.snapshot->size());
    if (timing_.trace_hitches)
        std::printf("[timing] Frame %llu prefetch %llu valid %u ready %u\n",
                    static_cast<unsigned long long>(presented_frames_ + 1),
                    static_cast<unsigned long long>(object.serial), unsigned(valid), unsigned(ready));
    if (!valid) return;
    // Publication ends worker access. A deferred job can still share
    // the backing bytes with another job, so keep only exclusive storage.
    if (prefetch_mode_ == 7 && job.snapshot->size() >= (8u << 20) &&
        job.snapshot->capacity() <= (32u << 20) && job.snapshot.use_count() == 1 &&
        (!spare_snapshot_ || job.snapshot->size() > spare_snapshot_->size())) {
        retired_bc_ = {};
        snapshot_serial_ = 0;
        // Current GPU copy destinations have a single mip. Only retain
        // compressed multi-mip 2D images, which are sampled and never written.
        if (retain_bc_ && object.d.target == NVN_TEXTURE_TARGET_2D && object.d.levels > 1 &&
            object.d.format >= NVN_FORMAT_RGB_DXT1 && object.d.format <= NVN_FORMAT_BPTC_UFLOAT &&
            job.staging_bytes <= (32u << 20) &&
            job.extra_bytes - job.staging_bytes - object.L.size <= (32u << 20)) {
            snapshot_serial_ = object.serial;
            snapshot_desc_ = object.d;
        }
        spare_snapshot_ = std::move(job.snapshot);
    }
    if (job.small_blocks && timing_.trace_hitches)
        std::printf("[timing] Frame %llu learned block upload %llu, %ux%u format %u\n",
                    static_cast<unsigned long long>(presented_frames_ + 1),
                    static_cast<unsigned long long>(object.serial), unsigned(object.d.width),
                    unsigned(object.d.height), unsigned(object.d.format));
    auto &texture = textures_.emplace(object.serial, std::move(job.texture)).first->second;
    if (texture.ready) {
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu reused retired BC image %llu\n",
                        (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial);
        texture.ready = false;
        texture.uploaded = true;
        ++timing_.textures;
        return;
    }
    if (job.copy_complete) {
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu completed %s upload %llu\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        object.d.target == NVN_TEXTURE_TARGET_2D ? "image" : "array",
                        static_cast<unsigned long long>(object.serial));
        ++timing_.uploads;
    } else if (job.commands.list) {
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu recorded array upload %llu\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        static_cast<unsigned long long>(object.serial));
        temporary_.push_back(std::move(job.upload));
        upload_commands_.push_back(std::move(job.commands));
        ++timing_.uploads;
    } else {
        upload_texture(texture, object, std::move(job.upload));
    }
    texture.uploaded = true;
    ++timing_.textures;
}

void Replay::Device::upload_texture(Texture &texture, const tex_t &object, ComPtr<ID3D12Resource> upload)
{
    const auto start = timing_.now();
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    if (upload) {
        const auto desc = texture.gpu->GetDesc();
        const UINT count = UINT(desc.MipLevels) * desc.DepthOrArraySize;
        footprints.resize(count);
        device_->GetCopyableFootprints(&desc, 0, count, 0, footprints.data(), nullptr, nullptr, nullptr);
    } else {
        upload = stage_texture(texture, object, footprints);
    }
    record_texture_upload(list_.Get(), texture.gpu.Get(), upload.Get(), footprints);
    temporary_.push_back(std::move(upload));
    ++timing_.uploads;
    const auto elapsed = timing_.now() - start;
    timing_.upload_cost += elapsed;
    if (timing_.trace_hitches)
        std::printf("[timing] Frame %llu foreground upload %llu, %ux%u target %d format %d, %llu bytes, ticks %lld\n",
                    (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial,
                    unsigned(object.d.width), unsigned(object.d.height), int(object.d.target), int(object.d.format),
                    (unsigned long long)object.L.size, (long long)elapsed);
}

void Replay::Device::prepare_texture(Texture &texture, const tex_t &object)
{
    if (texture.linear_checked) return;
    int block_width, block_height;
    nvn_fmt_bpb(object.d.format, &block_width, &block_height);
    const auto pool = reinterpret_cast<uint64_t>(object.pool);
    const bool cpu_linear = (object.d.flags & NVN_TEXTURE_FLAGS_LINEAR) && object.d.levels == 1 &&
        object.d.target == NVN_TEXTURE_TARGET_2D && block_width == 1 && block_height == 1 &&
        pool && guest_access_.readable && guest_access_.readable(pool, sizeof(pool_t)) &&
        !(object.pool->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS);
    if (cpu_linear) {
        refresh_linear_texture(texture, object);
    } else if (!texture.ready && !texture.uploaded) {
        upload_texture(texture, object);
        texture.uploaded = true;
    }
}

void Replay::Device::refresh_linear_texture(Texture &texture, const tex_t &object)
{
    const auto started = timing_.now();
    texture.linear_checked = true;
    const auto format = texture_storage_format(object.d.format);
    const auto bytes = expanded_texture(format)
        ? uint64_t(object.d.width) * nvn_fmt_bpb(format, nullptr, nullptr) : texture.row_bytes;
    const auto stride = nvn_tex_linear_stride(&object.d, &object.L, 0);
    const auto rows = texture.rows;
    if (!rows || stride < bytes || (rows - 1) * stride + bytes > object.L.size)
        throw std::runtime_error("Invalid NVN linear texture storage");
    const auto source = guest_bytes(reinterpret_cast<uint64_t>(object.mem), (rows - 1) * stride + bytes);
    auto &shadow = texture.linear_shadow;
    const bool first = shadow.empty();
    if (first) shadow.resize(rows * bytes);
    // Poll before comparing so writes during the scan remain visible next time.
    // The host discards a baseline on overlapping observers or remapping.
    if (first) texture.linear_ticket = 0;
    if (guest_access_.linear_unchanged && source.size() >= 1024 * 1024) {
        if (guest_access_.linear_unchanged(reinterpret_cast<uint64_t>(source.data()), source.size(),
                                           texture.linear_ticket) && !first) return;
    } else {
        texture.linear_ticket = 0;
    }
    if (!first && stride == bytes && !std::memcmp(shadow.data(), source.data(), shadow.size())) return;

    unsigned first_row = rows, end_row = 0;
    for (unsigned row = 0; row < rows; ++row) {
        const auto *data = source.data() + row * stride;
        const auto *copy = shadow.data() + row * bytes;
        if (first || std::memcmp(copy, data, bytes)) {
            first_row = std::min(first_row, row);
            end_row = row + 1;
        }
    }
    if (first_row == rows) return;
    if (first && (texture.ready || texture.uploaded)) {
        // A GPU copy can populate the image before it is sampled.
        for (unsigned row = 0; row < rows; ++row)
            std::memcpy(shadow.data() + row * bytes, source.data() + row * stride, bytes);
        return;
    }

    auto footprint = texture.footprint;
    footprint.Offset = 0;
    footprint.Footprint.Height = end_row - first_row;
    const auto pitch = footprint.Footprint.RowPitch;
    const auto upload_size = uint64_t(pitch) * (end_row - first_row);
    auto upload = buffer(upload_size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void *mapped = nullptr;
    D3D12_RANGE no_read{};
    check(upload->Map(0, &no_read, &mapped), "Map NVN linear texture rows");
    for (unsigned row = first_row; row < end_row; ++row) {
        const auto *data = source.data() + row * stride;
        auto *dest = static_cast<std::byte *>(mapped) + uint64_t(row - first_row) * pitch;
        if (expanded_texture(format)) expand_texture_row(format, dest, data, object.d.width);
        else std::memcpy(dest, data, bytes);
        std::memcpy(shadow.data() + row * bytes, data, bytes);
    }
    upload->Unmap(0, nullptr);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = upload.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = footprint;
    dst.pResource = texture.gpu.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    transition(dst.pResource, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyTextureRegion(&dst, 0, first_row, 0, &src, nullptr);
    transition(dst.pResource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    temporary_.push_back(std::move(upload));
    texture.uploaded = true;
    ++timing_.uploads;
    timing_.upload_cost += timing_.now() - started;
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
    const bool convert = source.d.format != destination.d.format;
    const bool convertible = color_target_format(source.d.format) && color_target_format(destination.d.format);
    const bool mirror_x = copy.flags & NVN_COPY_FLAGS_MIRROR_X_BIT;
    const bool mirror_y = copy.flags & NVN_COPY_FLAGS_MIRROR_Y_BIT;
    const bool transform = mirror_x || mirror_y || copy.sr.width != copy.dr.width || copy.sr.height != copy.dr.height;
    if (!valid(source, copy.sv, copy.has_sv, copy.sr) || !valid(destination, copy.dv, copy.has_dv, copy.dr) ||
        source.serial == destination.serial || (convert && !convertible) ||
        (copy.flags & ~(NVN_COPY_FLAGS_ENGINE_2D_BIT | NVN_COPY_FLAGS_LINEAR_FILTER_BIT |
                        NVN_COPY_FLAGS_MIRROR_X_BIT | NVN_COPY_FLAGS_MIRROR_Y_BIT)))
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
    if (tracing_frame())
        std::fprintf(stderr, "[nvn] Copy image #%llu (%d,%d %dx%d) to #%llu (%d,%d %dx%d)\n",
                     static_cast<unsigned long long>(source.serial), copy.sr.xoffset, copy.sr.yoffset,
                     copy.sr.width, copy.sr.height, static_cast<unsigned long long>(destination.serial),
                     copy.dr.xoffset, copy.dr.yoffset, copy.dr.width, copy.dr.height);
    const auto depth = depth_format(source.d.format);
    if (depth.resource != DXGI_FORMAT_UNKNOWN && !convert) {
        select_depth(source, copy.has_sv ? &copy.sv : nullptr, nullptr);
        select_depth(destination, copy.has_dv ? &copy.dv : nullptr, nullptr);
        auto &src = depth_targets_.at(source.serial)->second;
        auto &dst = depth_targets_.at(destination.serial)->second;
        const auto full = [](const tex_t &texture, const NVNcopyRegion &r) {
            return !r.xoffset && !r.yoffset &&
                unsigned(r.width) == texture.d.width && unsigned(r.height) == texture.d.height;
        };
        if (transform || !full(source, copy.sr) || !full(destination, copy.dr)) {
            if (src.gpu.Get() == dst.gpu.Get())
                throw std::runtime_error("Unsupported NVN depth blit within one D3D12 resource");
            blit_texture(src.gpu.Get(), src.state, dst, copy.sr, copy.dr, false, mirror_y, false, false, &depth, mirror_x);
            return;
        }
        if (src.gpu.Get() == dst.gpu.Get()) return;
        const auto src_state = src.state, dst_state = dst.state;
        transition(src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(dst, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        from.pResource = src.gpu.Get();
        to.pResource = dst.gpu.Get();
        for (unsigned plane = 0; plane < (depth.stencil ? 2u : 1u); ++plane) {
            from.SubresourceIndex = to.SubresourceIndex = plane;
            list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        transition(src, src_state);
        transition(dst, dst_state);
        dst.mark_written();
        return;
    }
    if (!color_target_format(source.d.format))
        throw std::runtime_error("Unsupported NVN image copy texel format " + std::to_string(source.d.format));

    const auto image = [this](const tex_t &object, bool reading, bool preserve) {
        if (auto target = targets_.find(object.serial); target != targets_.end()) {
            if (!reading) target->second.mark_written();
            return std::pair{target->second.gpu.Get(), target->second.state};
        }
        if (!textures_.contains(object.serial))
            add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height);
        auto &texture = textures_.at(object.serial);
        if (preserve) prepare_texture(texture, object);
        if (!reading) texture.gpu_written = texture.uploaded = true;
        return std::pair{texture.gpu.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE};
    };
    const bool partial = copy.dr.xoffset || copy.dr.yoffset ||
        static_cast<uint32_t>(copy.dr.width) != destination.d.width ||
        static_cast<uint32_t>(copy.dr.height) != destination.d.height;
    const auto [source_gpu, source_state] = image(source, true, true);
    if (convert || transform) {
        if (partial && !targets_.contains(destination.serial)) image(destination, true, true);
        const auto attachment = select_color(destination, copy.has_dv ? &copy.dv : nullptr, nullptr);
        blit_texture(source_gpu, source_state, targets_.at(attachment.serial), copy.sr, copy.dr,
                     (copy.flags & NVN_COPY_FLAGS_LINEAR_FILTER_BIT) != 0, mirror_y,
                     source.d.format == NVN_FORMAT_RGBA8_SRGB, destination.d.format == NVN_FORMAT_RGBA8_SRGB,
                     nullptr, mirror_x);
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

void Replay::Device::evaluate_dlss(std::span<const std::byte> payload)
{
    constexpr size_t offset = (sizeof(p_dlss) + 7) & ~size_t{7};
    if (payload.size() != offset + DLSS_TEXTURES * sizeof(tex_t))
        throw std::runtime_error("Invalid NVN DLSS evaluation record");
    auto evaluation = read_payload<p_dlss>(payload.first(sizeof(p_dlss)));
    std::array<tex_t, DLSS_TEXTURES> textures{};
    for (size_t i = 0; i < textures.size(); ++i) {
        if (!evaluation.tex[i]) continue;
        const auto snapshot = payload.subspan(offset + i * sizeof(tex_t), sizeof(tex_t));
        if (reinterpret_cast<const std::byte *>(evaluation.tex[i]) != snapshot.data())
            throw std::runtime_error("Invalid NVN DLSS texture snapshot");
        textures[i] = read_payload<tex_t>(snapshot);
        evaluation.tex[i] = &textures[i];
    }
    if (!evaluation.tex[DLSS_COLOR] || !evaluation.tex[DLSS_OUTPUT])
        throw std::runtime_error("NVN DLSS evaluation lacks a scene color or output texture");
    const auto rectangle = [&](unsigned index, int width, int height) {
        const auto &texture = textures[index];
        const int x = evaluation.base[index][0], y = evaluation.base[index][1];
        if (x < 0 || y < 0 || x >= int(texture.d.width) || y >= int(texture.d.height))
            throw std::runtime_error("NVN DLSS subrectangle is outside its texture");
        const int available_width = int(texture.d.width) - x;
        const int available_height = int(texture.d.height) - y;
        return NVNcopyRegion{x, y, 0, width > 0 ? std::min(width, available_width) : available_width,
                            height > 0 ? std::min(height, available_height) : available_height, 1};
    };
    struct ColorCopy {
        p_copy_t2t command;
        std::array<tex_t, 2> images;
    } fallback{};
    static_assert(offsetof(ColorCopy, images) == ((sizeof(p_copy_t2t) + 7) & ~size_t{7}));
    fallback.images = {textures[DLSS_COLOR], textures[DLSS_OUTPUT]};
    auto &copy = fallback.command;
    copy.src = &fallback.images[0];
    copy.dst = &fallback.images[1];
    copy.sr = rectangle(DLSS_COLOR, evaluation.iw, evaluation.ih);
    copy.dr = rectangle(DLSS_OUTPUT, evaluation.ow, evaluation.oh);
    copy.flags = NVN_COPY_FLAGS_LINEAR_FILTER_BIT;
#ifdef NVN_D3D12_FSR3
    if (temporal_requested_ && !use_sgsr2_) {
        if (temporal_dlss(evaluation, copy)) return;
        if (temporal_upscaler_) temporal_upscaler_->reset_history();
        if (tracing_frame())
            std::fprintf(stderr, "[nvn] FSR 3.1 fell back to the spatial DLSS replacement\n");
    }
#endif
    copy_textures(std::as_bytes(std::span(&fallback, 1)));
}

#ifdef NVN_D3D12_FSR3
bool Replay::Device::temporal_dlss(const p_dlss &evaluation, const p_copy_t2t &copy)
{
    if (temporal_failed_) return false;
    const auto &src = *copy.src;
    const auto &dst = *copy.dst;
    const auto *depth = evaluation.tex[DLSS_DEPTH];
    const auto *motion = evaluation.tex[DLSS_MOTION];
    const auto &sr = copy.sr;
    const auto &dr = copy.dr;
    const auto w = static_cast<unsigned>(sr.width), h = static_cast<unsigned>(sr.height);
    if (tracing_frame()) {
        std::fprintf(stderr, "[nvn] FSR 3.1 inputs %dx%d -> %dx%d flags %#x, jitter %.3f %.3f, motion scale %.3f %.3f, reset %u\n",
                     sr.width, sr.height, dr.width, dr.height, evaluation.flags, evaluation.jitter[0], evaluation.jitter[1],
                     evaluation.mv[0], evaluation.mv[1], evaluation.reset);
        for (unsigned i : {DLSS_COLOR, DLSS_DEPTH, DLSS_MOTION, DLSS_OUTPUT}) {
            if (const auto *texture = evaluation.tex[i])
                std::fprintf(stderr, "[nvn] FSR 3.1 texture %u: %ux%u format %#x origin %d,%d\n", i,
                             texture->d.width, texture->d.height, texture->d.format,
                             evaluation.base[i][0], evaluation.base[i][1]);
        }
    }
    // The compiled passes expect inverted depth and unjittered, render-size
    // motion vectors. Cropped inputs need separate resource preparation.
    constexpr unsigned low_resolution_motion = 2, jittered_motion = 4, inverted_depth = 8;
    if (!depth || !motion || w < 64 || h < 64 || dr.width < sr.width || dr.height < sr.height ||
        sr.xoffset || sr.yoffset || (evaluation.flags & (low_resolution_motion | jittered_motion | inverted_depth)) !=
                                  (low_resolution_motion | inverted_depth) ||
        !std::isfinite(evaluation.pre_exposure) || evaluation.pre_exposure <= 0 ||
        evaluation.base[DLSS_DEPTH][0] || evaluation.base[DLSS_DEPTH][1] ||
        evaluation.base[DLSS_MOTION][0] || evaluation.base[DLSS_MOTION][1] ||
        src.serial == dst.serial || motion->serial == dst.serial || depth->serial == dst.serial ||
        !color_target_format(dst.d.format)) return false;
    const auto full_input = [w, h](const tex_t &t) {
        return t.d.target == NVN_TEXTURE_TARGET_2D && t.d.levels == 1 && t.d.samples <= 1 &&
               t.d.width == w && t.d.height == h;
    };
    if (!full_input(src) || !full_input(*depth) || !full_input(*motion)) return false;
    const auto color_input = [&](const tex_t &t) -> TemporalInput {
        const auto format = texture_format(t.d.format);
        if (const auto at = targets_.find(t.serial); at != targets_.end())
            return {at->second.gpu.Get(), format, at->second.state};
        if (const auto at = textures_.find(t.serial); at != textures_.end() && at->second.uploaded)
            return {at->second.gpu.Get(), format, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE};
        return {};
    };
    const auto at_depth = depth_targets_.find(depth->serial);
    if (at_depth == depth_targets_.end()) return false;
    const auto &z = at_depth->second->second;
    TemporalFrame frame{{color_input(src), {z.gpu.Get(), z.layout.sampled, z.state}, color_input(*motion)},
                        w, h, static_cast<unsigned>(dr.width), static_cast<unsigned>(dr.height),
                        {evaluation.jitter[0], evaluation.jitter[1]},
                        {evaluation.mv[0], evaluation.mv[1]}, evaluation.pre_exposure, evaluation.reset != 0,
                        upscale_sharpening_};
    if (std::ranges::any_of(frame.inputs, [](const auto &input) {
        return !input.image || input.format == DXGI_FORMAT_UNKNOWN;
    }) || frame.inputs[0].image == frame.inputs[1].image ||
          frame.inputs[0].image == frame.inputs[2].image ||
          frame.inputs[1].image == frame.inputs[2].image) return false;
    const auto attachment = select_color(dst, nullptr, nullptr);
    return temporal_blit(frame, targets_.at(attachment.serial), dr, dst.d.format == NVN_FORMAT_RGBA8_SRGB,
                         evaluation.net);
}

bool Replay::Device::temporal_scene(ColorTarget &target)
{
    auto &s = scene_;
    if (!s.depth || !s.color || s.last == presented_frames_ || !s.cameras.contains(s.depth) ||
        !targets_.contains(s.color) || !depth_targets_.contains(s.depth)) return false;
    const auto &src = targets_.at(s.color);
    const auto &z = depth_targets_.at(s.depth)->second;
    const unsigned w = src.width(0), h = src.height(0), ow = target.width(0), oh = target.height(0);
    if (&src == &target || src.format != DXGI_FORMAT_R11G11B10_FLOAT || src.mips != 1 ||
        src.slices != 1 || z.slices != 1 || z.layout.sampled != DXGI_FORMAT_R32_FLOAT ||
        w != z.width(0) || h != z.height(0) || w < 64 || h < 64 || w >= ow || h >= oh) return false;
    const auto &current = s.cameras.at(s.depth);
    const auto shifted = s.shifted[s.depth];
    const auto jitter = shifted ? s.jitter : std::array<float, 2>{};
    bool reset = !s.previous.tangent || s.last + 1 != presented_frames_ ||
                 s.width != w || s.height != h || s.output != ow;
    TemporalCamera camera{{}, {2,-1}, {-1,1}, current.tangent, current.near_plane};
    if (!current.transform(reset ? current : s.previous, camera.current_to_previous)) return false;
    const auto &m = camera.current_to_previous;
    // Reject cuts when the old camera no longer sees the new view centre at infinity.
    if (m[14] + m[15] <= 0 || std::abs(m[2] + m[3]) > 0.5f || std::abs(m[6] + m[7]) > 0.5f)
        reset = true;
    TemporalFrame frame{{TemporalInput{src.gpu.Get(), src.format, src.state},
                         {z.gpu.Get(), z.layout.sampled, z.state}, {}},
                        w, h, ow, oh, {jitter[0],jitter[1]}, {}, 1.f, reset, upscale_sharpening_, &camera};
    if (!temporal_blit(frame, target, {0,0,0,int(ow),int(oh),1}, false, UINT64_MAX)) return false;
    if (use_sgsr2_) remember_sgsr_scene(w, h, ow, oh);
    if (tracing_frame() || s.width != w || s.height != h || (use_sgsr2_ && presented_frames_ % 240 == 0))
        std::fprintf(stderr, "[nvn] %s scene %ux%u -> %ux%u reset %d jitter %.4f %.4f draws %u\n",
                     use_sgsr2_ ? "SGSR 2" : "FSR 3.1", w,h,ow,oh,reset,jitter[0],jitter[1],shifted);
    s.width = w;
    s.height = h;
    s.output = ow;
    s.last = presented_frames_;
    s.previous = current;
    return true;
}

bool Replay::Device::temporal_blit(const TemporalFrame &frame, ColorTarget &destination,
                                   const NVNcopyRegion &dr, bool srgb, uint64_t network)
{
    if (!temporal_upscaler_) {
        if (const auto *reason = fsr3_unavailable()) {
            std::fprintf(stderr, "[nvn] Temporal upscale unavailable: %s. Using the original resolve.\n", reason);
            temporal_failed_ = true;
            return false;
        }
        try {
            create_notified_pipeline(guest_access_.pipeline_creation, [&] {
                temporal_upscaler_ = std::make_unique<TemporalUpscaler>(device_.Get(), use_sgsr2_);
                return S_OK;
            });
        } catch (const std::exception &error) {
            std::fprintf(stderr, "[nvn] Temporal upscale setup failed: %s. Using the original resolve.\n", error.what());
            temporal_failed_ = true;
            return false;
        }
    }
    if (temporal_network_ != network) {
        temporal_upscaler_->reset_history();
        temporal_network_ = network;
    }
    const auto allocate = [](void *context, UINT count) {
        auto &page = static_cast<Device *>(context)->reserve_descriptors(count, 0);
        const auto offset = uint64_t(page.views_used) * page.view_step;
        page.views_used += count;
        return TemporalDescriptors{{page.view_cpu.ptr + offset}, {page.view_gpu.ptr + offset}, page.view_step};
    };
    end_occlusion();
    auto *output = temporal_upscaler_->dispatch(list_.Get(), frame, allocate, this, temporary_);
    const NVNcopyRegion scaled{0, 0, 0, dr.width, dr.height, 1};
    blit_texture(output, D3D12_RESOURCE_STATE_COMMON, destination, scaled, dr, false, false,
                 false, srgb, nullptr, false,
                 use_sgsr2_ && frame.sharpen ? SpatialPass::rcas : SpatialPass::none);
    frame_info_ = {use_sgsr2_ ? Upscaler::sgsr2 : Upscaler::fsr31, frame.width, frame.height};
    if (tracing_frame()) std::fprintf(stderr, "[nvn] %s temporal evaluation recorded\n",
                                     use_sgsr2_ ? "SGSR 2" : "FSR 3.1");
    return true;
}
#endif

void Replay::Device::blit_texture(ID3D12Resource *source, D3D12_RESOURCE_STATES before,
                                 ColorTarget &destination, const NVNcopyRegion &sr,
                                 const NVNcopyRegion &dr, bool linear, bool flip_y, bool source_srgb, bool dest_srgb,
                                 const DepthFormat *depth, bool flip_x, SpatialPass spatial)
{
    const bool stencil = depth && depth->stencil;
    const auto size = source->GetDesc();
    const bool full = spatial == SpatialPass::easu && !sr.xoffset && !sr.yoffset &&
                      UINT64(sr.width) == size.Width && UINT(sr.height) == size.Height;
    const bool compose = spatial == SpatialPass::compose;
    const unsigned mode = spatial == SpatialPass::sgsr ? 8 : compose ? 7 : spatial == SpatialPass::pack_luma ? 6 : full ? 5 : spatial == SpatialPass::easu ? 3 : spatial == SpatialPass::rcas ? 4
                                         : stencil ? 2 : unsigned(linear);
    const bool spatial_blit = spatial != SpatialPass::none;
    const unsigned views = compose ? 3 : stencil ? 2 : 1;
    auto &root = blit_roots_[mode];
    const auto format = depth ? depth->target : dest_srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : destination.format;
    auto &pipeline = blit_pipelines_[mode][format];
    if (!root) {
        D3D12_DESCRIPTOR_RANGE srv{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, views, 0, 0, 0};
        D3D12_ROOT_PARAMETER bindings[2]{};
        bindings[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        bindings[0].DescriptorTable = {1, &srv};
        bindings[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        bindings[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        bindings[1].Constants = {0, 0, spatial_blit ? 12u : 4u};
        bindings[1].ShaderVisibility = spatial_blit ? D3D12_SHADER_VISIBILITY_ALL : D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = linear ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC layout{2, bindings, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        root = root_signature(device_.Get(), layout);
    }
    if (!pipeline) {
        if (stencil) {
            D3D12_FEATURE_DATA_D3D12_OPTIONS features{};
            if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &features, sizeof(features))) ||
                !features.PSSpecifiedStencilRefSupported)
                throw std::runtime_error("D3D12 stencil blits require a pixel shader stencil reference");
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root.Get();
        desc.VS = {texture_blit_vertex_dxil, sizeof(texture_blit_vertex_dxil)};
        desc.PS = {texture_blit_fragment_dxil, sizeof(texture_blit_fragment_dxil)};
        if (spatial == SpatialPass::easu) desc.PS = {fsr1_easu_dxil, sizeof(fsr1_easu_dxil)};
        if (full) desc.PS = {fsr1_full_dxil, sizeof(fsr1_full_dxil)};
        if (spatial == SpatialPass::pack_luma) desc.PS = {hexagon_pack_dxil, sizeof(hexagon_pack_dxil)};
        if (spatial == SpatialPass::sgsr) desc.PS = {sgsr1_dxil, sizeof(sgsr1_dxil)};
        if (compose) desc.PS = {hexagon_compose_dxil, sizeof(hexagon_compose_dxil)};
        if (spatial == SpatialPass::rcas) desc.PS = {fsr1_rcas_dxil, sizeof(fsr1_rcas_dxil)};
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        if (depth) {
            desc.PS = stencil ? D3D12_SHADER_BYTECODE{texture_blit_depth_stencil_dxil, sizeof(texture_blit_depth_stencil_dxil)}
                              : D3D12_SHADER_BYTECODE{texture_blit_depth_dxil, sizeof(texture_blit_depth_dxil)};
            desc.DSVFormat = format;
            auto &ds = desc.DepthStencilState;
            ds.DepthEnable = TRUE;
            ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            ds.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            ds.StencilEnable = stencil;
            ds.StencilReadMask = ds.StencilWriteMask = 0xff;
            ds.FrontFace = ds.BackFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
                                         D3D12_STENCIL_OP_REPLACE, D3D12_COMPARISON_FUNC_ALWAYS};
        } else {
            desc.NumRenderTargets = 1;
            desc.RTVFormats[0] = format;
        }
        desc.SampleDesc.Count = 1;
        check(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline)), "Create NVN texture blit pipeline");
    }

    auto &page = reserve_descriptors(views, 0);
    const auto increment = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const auto descriptor = page.views_used * uint64_t(increment);
    page.views_used += views;
    auto cpu = page.views->GetCPUDescriptorHandleForHeapStart();
    auto gpu = page.views->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += descriptor;
    gpu.ptr += descriptor;
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    view.Format = depth ? depth->sampled : size.Format;
    if (view.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS)
        view.Format = source_srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    if (view.Format == DXGI_FORMAT_R32_TYPELESS) view.Format = DXGI_FORMAT_R32_FLOAT;
    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    view.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(source, &view, cpu);
    if (compose) {
        view.Format = DXGI_FORMAT_R8_UNORM;
        cpu.ptr += increment;
        device_->CreateShaderResourceView(hexagon_->sample->output.Get(), &view, cpu);
        cpu.ptr += increment;
        device_->CreateShaderResourceView(hexagon_->sample->luma.gpu.Get(), &view, cpu);
    }
    if (stencil) {
        view.Format = depth->resource == DXGI_FORMAT_R24G8_TYPELESS
            ? DXGI_FORMAT_X24_TYPELESS_G8_UINT : DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
        view.Texture2D.PlaneSlice = 1;
        cpu.ptr += increment;
        device_->CreateShaderResourceView(source, &view, cpu);
    }
    const float width = static_cast<float>(size.Width), height = static_cast<float>(size.Height);
    const float coordinates[] = {(sr.xoffset + (flip_x ? sr.width : 0)) / width,
                                 (sr.yoffset + (flip_y ? sr.height : 0)) / height,
                                 (flip_x ? -sr.width : sr.width) / width,
                                 (flip_y ? -sr.height : sr.height) / height};
    const D3D12_VIEWPORT viewport{float(dr.xoffset), float(dr.yoffset), float(dr.width), float(dr.height), 0, 1};
    const D3D12_RECT rectangle{dr.xoffset, dr.yoffset, dr.xoffset + dr.width, dr.yoffset + dr.height};
    const auto rtv = dest_srgb ? destination.view(0, true, 0) : destination.heap->GetCPUDescriptorHandleForHeapStart();
    if (before != D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE)
        transition(source, before, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    list_->SetGraphicsRootSignature(root.Get());
    list_->SetPipelineState(pipeline.Get());
    list_->SetGraphicsRootDescriptorTable(0, gpu);
    if (spatial_blit) {
        const float constants[]{float(sr.xoffset), float(sr.yoffset), float(sr.width), float(sr.height),
                                float(dr.xoffset), float(dr.yoffset), float(dr.width), float(dr.height),
                                width, height, flip_y ? 1.0f : 0.0f,
                                sgsr_detail_ && upscale_sharpening_ ? (use_sgsr2_ ? 2.0f : 1.0f) : 0.0f};
        list_->SetGraphicsRoot32BitConstants(1, static_cast<UINT>(std::size(constants)), constants, 0);
    } else {
        list_->SetGraphicsRoot32BitConstants(1, 4, coordinates, 0);
    }
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->RSSetViewports(1, &viewport);
    list_->RSSetScissorRects(1, &rectangle);
    if (depth) {
        transition(destination, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list_->OMSetRenderTargets(0, nullptr, FALSE, &rtv);
    } else {
        transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }
    // The fullscreen triangle implements a copy, not a guest draw.
    end_occlusion();
    list_->DrawInstanced(3, 1, 0, 0);
    if (trace_dred_) draw_breadcrumbs_.push_back({"blit", "blit", NVN_DRAW_PRIMITIVE_TRIANGLES, 3, -1});
    if (before != D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE)
        transition(source, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, before);
    destination.mark_written();
}

struct PrimitiveTopology {
    D3D12_PRIMITIVE_TOPOLOGY_TYPE type;
    D3D_PRIMITIVE_TOPOLOGY topology;
    bool strip = false;
};

PrimitiveTopology primitive_topology(int primitive)
{
    switch (primitive) {
    case NVN_DRAW_PRIMITIVE_POINTS: return {D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, D3D_PRIMITIVE_TOPOLOGY_POINTLIST};
    case NVN_DRAW_PRIMITIVE_LINES: return {D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE, D3D_PRIMITIVE_TOPOLOGY_LINELIST};
    case NVN_DRAW_PRIMITIVE_LINE_STRIP: return {D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE, D3D_PRIMITIVE_TOPOLOGY_LINESTRIP, true};
    case NVN_DRAW_PRIMITIVE_TRIANGLES: return {D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST};
    case NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP: case NVN_DRAW_PRIMITIVE_QUAD_STRIP:
        return {D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP, true};
    default: throw std::runtime_error("Unsupported NVN draw primitive " + std::to_string(primitive));
    }
}

template<class Command>
Command read_draw(std::span<const std::byte> payload)
{
    if (payload.size() != offsetof(Command, ind) && payload.size() != sizeof(Command))
        throw std::runtime_error("Invalid NVN draw record");
    Command command{};
    std::memcpy(&command, payload.data(), payload.size());
    if (command.count < 0 || command.instances < 0 || command.base_instance < 0 || command.ind || command.mdi_cnt)
        throw std::runtime_error("Unsupported NVN draw arguments for primitive " + std::to_string(command.prim));
    return command;
}

void Replay::Device::draw(std::span<const std::byte> payload, bool indexed, const GraphicsProgram *program,
                          ColorTarget *target, Texture *texture, BlendMode blend, const DrawRegion &region)
{
    if (!program || !target) throw std::runtime_error("NVN draw needs a program and target");
    if ((indexed ? read_draw<p_draw_idx>(payload).prim : read_draw<p_draw>(payload).prim) !=
        NVN_DRAW_PRIMITIVE_TRIANGLES)
        throw std::runtime_error("The NVN preview pipeline only draws triangles");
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
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    transition(*target, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto rtv = target->view();
    list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    emit_draw(payload, indexed, false);
    target->mark_written();
}

void Replay::Device::set_draw_region(const ColorTarget &target, const DrawRegion &region, unsigned level)
{
    const auto width = target.width(level), height = target.height(level);
    D3D12_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height),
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
    const auto scissor = scissor_rect(region, width, height);
    list_.record([viewport, scissor](auto *list) {
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
    });
}

bool Replay::Device::resolve_indexed_indirect(p_draw_idx &draw)
{
    // The NVN record has the D3D12 layout. Guest index views are sized to
    // the draw and translated shaders take the two bases as root constants.
    // Resolve all five fields together before building either binding.
    using Args = D3D12_DRAW_INDEXED_ARGUMENTS;
    static_assert(sizeof(Args) == 20);
    const auto address = draw.ind;
    if (address % 4 || address > UINT64_MAX - sizeof(Args) ||
        draw.itype < NVN_INDEX_TYPE_UNSIGNED_BYTE || draw.itype > NVN_INDEX_TYPE_UNSIGNED_INT)
        throw std::runtime_error("Invalid NVN indexed indirect record");
    auto it = shader_storage_.lower_bound(address);
    if (it != shader_storage_.begin()) --it;
    for (; it != shader_storage_.end() && it->first < address + sizeof(Args); ++it) {
        const auto &[base, storage] = *it;
        if (!storage.shader_modified || base + storage.guest.size() <= address) continue;
        // Publish even a partial GPU write before reading the guest record.
        finish_segment();
        begin_segment();
        break;
    }
    const auto args = read_payload<Args>(guest_bytes(address, sizeof(Args)));
    // Direct records use zero instances as shorthand for one. Indirect
    // draws use zero to suppress the draw after GPU culling.
    if (!args.IndexCountPerInstance || !args.InstanceCount) return false;
    const auto offset = uint64_t(args.StartIndexLocation) << draw.itype;
    if (draw.ibuf > UINT64_MAX - offset || args.IndexCountPerInstance > INT_MAX ||
        args.InstanceCount > INT_MAX || args.StartInstanceLocation > INT_MAX)
        throw std::runtime_error("NVN indexed indirect range exceeds draw limits");
    draw.ibuf += offset;
    draw.count = int(args.IndexCountPerInstance);
    draw.instances = int(args.InstanceCount);
    draw.base_vertex = args.BaseVertexLocation;
    draw.base_instance = int(args.StartInstanceLocation);
    draw.ind = 0;
    return true;
}

// CPU projection and root CBVs must use the same snapshot key. Only a
// proven first-page read can ignore writes to the rest of the guest bank.
constexpr uint64_t constant_snapshot_size(uint64_t size, unsigned proven, bool direct)
{
    return proven == 256 && (direct || size == 65536) ? std::min<uint64_t>(size, 256) : size;
}

static_assert(constant_snapshot_size(48, 256, true) == 48);
static_assert(constant_snapshot_size(2048, 256, true) == 256);
static_assert(constant_snapshot_size(2048, 0, true) == 2048);
static_assert(constant_snapshot_size(2048, 256, false) == 2048);
static_assert(constant_snapshot_size(65536, 256, false) == 256);

// Reuse only the same retained CPU uploads that the ordinary draw selected.
// GPU-written buffers and in-segment replacements use different GPU addresses.
// Use only staged CPU constants. An overlapping compute write produces a
// separate GPU buffer, whose contents cannot be inferred from guest memory.
std::span<const uint32_t> Replay::Device::project_positions(
    const p_draw_idx &cmd, const NVNbufferRange &range, D3D12_GPU_VIRTUAL_ADDRESS vb,
    const ReplayState &state, const GraphicsShader &vertex)
{
    const unsigned stride = cmd.itype == NVN_INDEX_TYPE_UNSIGNED_SHORT ? 2 : 4;
    if (!input_page_.resource || range.size < (64u << 10) || range.size > (4u << 20) ||
        cmd.ibuf % stride || cmd.count % 3 ||
        state.region.viewport.n != 1 || !guest_access_.linear_unchanged) return {};
    const auto &vp = state.region.viewport.v[0];
    if (vp[0] != 0 || vp[1] != 0 || vp[2] < 1 || vp[3] < 1 || vp[2] > 4096 || vp[3] > 4096 ||
        std::floor(vp[2]) != vp[2] || std::floor(vp[3]) != vp[3]) return {};
    const auto width = static_cast<unsigned>(vp[2]), height = static_cast<unsigned>(vp[3]);
    const auto uniform = [&](unsigned binding, size_t bytes) -> const std::byte * {
        for (const auto &b : vertex.bindings) {
            if (b.kind != DMSH_VK_KIND_CBUF || b.set || b.binding != binding || b.reg < 0) continue;
            const auto &r = state.uniform_buffers.at(NVN_SHADER_STAGE_VERTEX).at(b.reg);
            const auto size = constant_snapshot_size(r.size, b.bytes, true);
            if (!r.address || size < bytes) return nullptr;
            const auto *snapshot = constant_uploads_.lookup({r.address, size});
            if (!snapshot) return nullptr;
            for (const auto &page : upload_pages_) {
                const auto offset = snapshot->gpu - page.resource->GetGPUVirtualAddress();
                if (offset <= page.used && bytes <= page.used - offset) return page.memory + offset;
            }
        }
        return nullptr;
    };
    const auto row = vertex.projection_row;
    if (row < 3 || row > 4092) return {};
    const auto *model = uniform(1, 48), *view = uniform(2, (row + 4) * 16);
    if (!model || !view) return {};
    PositionTransform transform;
    std::memcpy(&transform.model, model, 48);
    std::memcpy(&transform.view, view, 48);
    std::memcpy(&transform.clip[0], view + row * 16, 32);
    std::memcpy(&transform.clip[2], view + (row + 3) * 16, 16);

    const auto bytes = uint64_t(cmd.count) * stride;
    const auto ib = input_buffer(cmd.ibuf, bytes);
    const auto base = input_page_.resource->GetGPUVirtualAddress();
    const auto version = [&](uint64_t address, uint64_t size, uint64_t gpu) -> uint64_t {
        auto it = watched_inputs_.find({address, size});
        if (it == watched_inputs_.end() || it->second.segment != input_segment_ ||
            base + it->second.offset != gpu) return 0;
        return it->second.version;
    };
    const auto v = version(range.address, range.size, vb), i = version(cmd.ibuf, bytes, ib);
    if (!v || !i) return {};
    const auto key = std::pair{MeshKey{range.address, range.size, cmd.ibuf, bytes}, unsigned(state.depth.slice)};
    if (projections_.size() >= 16 && !projections_.contains(key)) return {};
    auto &p = projections_[key];
    // The same byte range can be rebound with a different index format.
    const bool same = p.vertex_version == v && p.index_version == i && p.index_stride == stride;
    if (same && p.subset.reusable(transform, width, height)) {
        p.last = presented_frames_;
        ++timing_.projected_draws;
        timing_.projected_indices_saved += cmd.count - p.subset.indices().size();
        return p.subset.indices();
    }
    if (!same || p.width != width || p.height != height || p.last + 1 < presented_frames_ ||
        p.transform.model != transform.model || p.transform.view != transform.view || p.transform.clip != transform.clip) {
        p.first = presented_frames_;
        p.transform = transform;
        p.index_stride = stride;
        p.width = width;
        p.height = height;
        p.vertex_version = v;
        p.index_version = i;
        p.subset = {};
        p.rejected = false;
    }
    p.last = presented_frames_;
    // Moving shadows can change every frame. Wait for a steady transform
    // and prepare at most one mesh during the normal fence wait.
    if (!p.rejected && !pending_projection_ && p.last - p.first >= 12) {
        pending_projection_ = &p;
        pending_projection_key_ = key.first;
    }
    return {};
}

void Replay::Device::prepare_projection()
{
    auto &p = *std::exchange(pending_projection_, nullptr);
    if (fence_->GetCompletedValue() >= fence_value_) return;
    const auto [va, vs, ia, is] = pending_projection_key_;
    const auto &v = watched_inputs_.at({va, vs}), &i = watched_inputs_.at({ia, is});
    auto vt = v.ticket, it = i.ticket;
    const auto unchanged = [&] {
        return v.version == p.vertex_version && i.version == p.index_version &&
               guest_access_.linear_unchanged(va, vs, vt) && guest_access_.linear_unchanged(ia, is, it);
    };
    p.first = presented_frames_;
    if (!unchanged()) return;
    std::vector<ProjectedPositions::Point> points(vs / sizeof(ProjectedPositions::Point));
    std::memcpy(points.data(), guest_bytes(va, vs).data(), points.size() * sizeof(points[0]));
    const auto elements = ProjectedPositions::decode(guest_bytes(ia, is), p.index_stride);
    if (!unchanged()) return;
    p.rejected = !p.subset.build(points, elements, p.transform, p.width, p.height);
    if (!p.rejected && timing_.trace_hitches)
        std::printf("[timing] Projected %zu indices to %zu at frame %llu\n", elements.size(),
                    p.subset.indices().size(), static_cast<unsigned long long>(presented_frames_ + 1));
}

uint64_t Replay::Device::compact_positions(const p_draw_idx &cmd, const NVNbufferRange &range,
                                           D3D12_VERTEX_BUFFER_VIEW &view)
{
    if (!input_page_.resource || range.size < (64u << 10) || range.size > (4u << 20) || cmd.ibuf % 4) return 0;
    const uint64_t bytes = uint64_t(cmd.count) * 4;
    const auto index_gpu = input_buffer(cmd.ibuf, bytes);
    const auto base = input_page_.resource->GetGPUVirtualAddress();
    const auto version = [&](uint64_t address, uint64_t length, uint64_t gpu) -> uint64_t {
        const auto it = watched_inputs_.find({address, length});
        if (it == watched_inputs_.end() || it->second.segment != input_segment_ ||
            base + it->second.offset != gpu) return 0;
        return it->second.version;
    };
    const auto v = version(range.address, range.size, view.BufferLocation);
    const auto i = version(cmd.ibuf, bytes, index_gpu);
    if (!v || !i) return 0;
    const MeshKey key{range.address, range.size, cmd.ibuf, bytes};
    if (compact_meshes_.size() >= 16 && !compact_meshes_.contains(key)) return 0;
    auto &mesh = compact_meshes_[key];
    const bool unchanged = v == mesh.vertex_version && i == mesh.index_version;
    const bool stable = mesh.reuse.observe(presented_frames_, unchanged);
    if (mesh.rejected) return 0;
    if (!mesh.resource) {
        mesh.vertex_version = v;
        mesh.index_version = i;
        if (!stable) return 0;
    }
    if (!mesh.resource || !unchanged) {
        if (!pending_mesh_) {
            pending_mesh_ = &mesh;
            pending_key_ = key;
        }
        return 0;
    }
    view.BufferLocation = mesh.resource->GetGPUVirtualAddress();
    view.SizeInBytes = mesh.vertex_bytes;
    ++timing_.compact_draws;
    return view.BufferLocation + mesh.vertex_bytes;
}

// Prepare one immutable mesh during the normal wait for a submitted list.
// Recheck both watch tickets before reading guest memory. A changed page
// (including a neighboring write) requires byte comparison before reuse.
void Replay::Device::prepare_positions()
{
    auto &mesh = *std::exchange(pending_mesh_, nullptr);
    if (fence_->GetCompletedValue() >= fence_value_) return;
    const auto [va, vs, ia, is] = pending_key_;
    auto &v = watched_inputs_.at({va, vs});
    auto &i = watched_inputs_.at({ia, is});
    auto vt = v.ticket, it = i.ticket;
    if (!guest_access_.linear_unchanged(va, vs, vt) || !guest_access_.linear_unchanged(ia, is, it)) return;
    const auto vertices = guest_bytes(va, vs), indices = guest_bytes(ia, is);
    mesh.vertex_version = v.version;
    mesh.index_version = i.version;
    if (mesh.resource) {
        mesh.rejected = std::memcmp(mesh.vertices.data(), vertices.data(), vs) ||
                        std::memcmp(mesh.indices.data(), indices.data(), is);
        return;
    }
    mesh.rejected = true;
    constexpr size_t budget = 16u << 20;
    if (vs + is > budget - mesh_bytes_) return;
    std::vector<std::byte> vertex_copy(vertices.begin(), vertices.end()), index_copy(indices.begin(), indices.end());
    CompactPositions packed;
    if (!packed.build(vertex_copy, index_copy)) return;
    if (!guest_access_.linear_unchanged(va, vs, vt) || !guest_access_.linear_unchanged(ia, is, it)) return;
    const auto vb = std::as_bytes(std::span(packed.vertices));
    const auto ib = std::as_bytes(std::span(packed.indices));
    const auto size = vb.size() + ib.size();
    if (size >= vs + is || vs + is + size > budget - mesh_bytes_) return;
    mesh.vertices = std::move(vertex_copy);
    mesh.indices = std::move(index_copy);
    mesh.bytes = vs + is + size;
    mesh_bytes_ += mesh.bytes;
    auto upload = buffer(size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    const D3D12_RANGE no_read{};
    void *mapped;
    check(upload->Map(0, &no_read, &mapped), "Map compact vertex and index buffers");
    std::memcpy(mapped, vb.data(), vb.size());
    std::memcpy(static_cast<std::byte *>(mapped) + vb.size(), ib.data(), ib.size());
    upload->Unmap(0, nullptr);
    mesh.vertex_bytes = UINT(vb.size());
    mesh.resource = std::move(upload);
    mesh.rejected = false;
    if (timing_.trace_hitches)
        std::printf("[timing] Compacted %zu indices to %zu distinct positions\n",
                    packed.indices.size(), packed.vertices.size());
}

void Replay::Device::emit_draw(std::span<const std::byte> payload, bool indexed, bool guest, bool byte_restart,
                              std::string_view vertex, std::string_view fragment, uint64_t compact,
                              std::span<const uint32_t> projected)
{
    if (indexed) {
        const auto command = read_draw<p_draw_idx>(payload);
        if (command.count == 0) return;
        const bool narrow = command.itype == NVN_INDEX_TYPE_UNSIGNED_BYTE;
        const bool wide = command.itype == NVN_INDEX_TYPE_UNSIGNED_INT;
        if (!wide && command.itype != NVN_INDEX_TYPE_UNSIGNED_SHORT && !(narrow && guest))
            throw std::runtime_error("Unsupported NVN index format");
        const uint64_t stride = wide ? 4 : 2;
        const uint64_t size = command.count * stride;
        if (size > UINT_MAX || (!narrow && command.ibuf % stride))
            throw std::runtime_error("Invalid NVN index range");
        D3D12_GPU_VIRTUAL_ADDRESS index_address;
        if (!projected.empty()) index_address = upload_bytes(std::as_bytes(projected), false);
        else if (compact) index_address = compact;
        else if (narrow) {
            const auto source = guest_bytes(command.ibuf, command.count);
            std::vector<uint16_t> indices(source.size());
            std::transform(source.begin(), source.end(), indices.begin(),
                           [byte_restart](std::byte value) -> uint16_t {
                               return byte_restart && value == std::byte{0xff} ? UINT16_MAX : std::to_integer<uint16_t>(value);
                           });
            index_address = upload_bytes(std::as_bytes(std::span(indices)), false);
        } else if (guest) {
            index_address = input_buffer(command.ibuf, size);
        } else {
            uint64_t offset;
            auto &indices = resolve(command.ibuf, size, offset);
            if (offset % stride) throw std::runtime_error("Unaligned GPU index range");
            transition(indices, D3D12_RESOURCE_STATE_INDEX_BUFFER);
            index_address = indices.gpu->GetGPUVirtualAddress() + offset;
        }
        const D3D12_INDEX_BUFFER_VIEW index_view{index_address,
            static_cast<UINT>(projected.empty() ? (compact ? size / 2 : size) : projected.size_bytes()),
            (!projected.empty() || (wide && !compact)) ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
        list_.record([value = index_view](auto *list) { list->IASetIndexBuffer(&value); });
        issue_indexed(command, projected.empty() ? command.count : static_cast<UINT>(projected.size()));
        if (trace_dred_) draw_breadcrumbs_.push_back({vertex, fragment, command.prim, command.count, command.itype});
    } else {
        const auto command = read_draw<p_draw>(payload);
        if (command.first < 0) throw std::runtime_error("Invalid NVN first vertex");
        begin_draw_queries();
        list_.call<&GraphicsList::DrawInstanced>(command.count, command.instances ? command.instances : 1,
                                                 command.first, command.base_instance);
        if (trace_dred_) draw_breadcrumbs_.push_back({vertex, fragment, command.prim, command.count, -1});
    }
    if (predicated_) list_.call<&GraphicsList::SetPredication>(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
}

void Replay::Device::issue_indexed(const p_draw_idx &command, UINT count)
{
    begin_draw_queries();
    list_.call<&GraphicsList::DrawIndexedInstanced>(count, command.instances ? command.instances : 1, 0,
                                                    command.base_vertex, command.base_instance);
}

void Replay::Device::begin_draw_queries()
{
    begin_occlusion();
    if (predicated_) {
        transition(predicate_, D3D12_RESOURCE_STATE_PREDICATION);
        list_.call<&GraphicsList::SetPredication>(predicate_.gpu.Get(), 0, skip_when_);
    }
}

std::span<const std::byte> Replay::Device::guest_bytes(uint64_t address, uint64_t size)
{
    if (!size || size > UINT32_MAX || address > UINT64_MAX - size)
        throw std::runtime_error("Unreadable NVN guest buffer");
    const auto end = address + size;
    if (cache_guest_pages_ && guest_access_.readable && readable_pages_.covers(address, end, guest_access_.readable))
        return {reinterpret_cast<const std::byte *>(address), static_cast<size_t>(size)};
    // A valid subrange can lie in a partially accessible page.
    const auto next = readable_ranges_.upper_bound(address);
    const auto prior = next == readable_ranges_.begin() ? readable_ranges_.end() : std::prev(next);
    const bool covered = prior != readable_ranges_.end() && end <= prior->second;
    if (!covered) {
        if (!guest_access_.readable || !guest_access_.readable(address, size))
            throw std::runtime_error("Unreadable NVN guest buffer");
        // NVN storage must stay mapped until the queue consumes the command list.
        if (prior != readable_ranges_.end() && address <= prior->second)
            prior->second = end;
        else
            readable_ranges_.emplace_hint(next, address, end);
    }
    return {reinterpret_cast<const std::byte *>(address), static_cast<size_t>(size)};
}

Replay::Device::UploadSlice Replay::Device::reserve_upload(size_t bytes, bool constant)
{
    timing_.upload += bytes;
    const auto size = (bytes + 255) & ~size_t{255};
    if (!size || (constant && size > 65536)) throw std::runtime_error("Invalid NVN GPU upload size");
    auto page = std::find_if(upload_pages_.begin(), upload_pages_.end(),
        [size](const UploadPage &item) { return size <= item.size - item.used; });
    if (page == upload_pages_.end()) {
        UploadPage item;
        item.size = std::max<size_t>(size, 2 * 1024 * 1024);
        item.resource = buffer(item.size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE no_read{};
        void *mapped;
        check(item.resource->Map(0, project_positions_ ? nullptr : &no_read, &mapped), "Map NVN upload page");
        item.memory = static_cast<std::byte *>(mapped);
        upload_pages_.push_back(std::move(item));
        page = std::prev(upload_pages_.end());
    }
    const auto offset = page->used;
    auto *mapped = page->memory + page->used;
    page->used += size;
    return {page->resource.Get(), offset, mapped, size};
}

std::pair<ID3D12Resource *, UINT64> Replay::Device::stage_bytes(std::span<const std::byte> data, bool constant)
{
    const auto [resource, offset, mapped, capacity] = reserve_upload(data.size(), constant);
    std::memcpy(mapped, data.data(), data.size());
    if (constant) std::memset(mapped + data.size(), 0, capacity - data.size());
    return {resource, offset};
}

D3D12_GPU_VIRTUAL_ADDRESS Replay::Device::upload_bytes(std::span<const std::byte> data, bool constant)
{
    const auto [resource, offset] = stage_bytes(data, constant);
    return resource->GetGPUVirtualAddress() + offset;
}

Replay::Device::ConstantUpload &Replay::Device::create_constant(std::span<const std::byte> data)
{
    const auto key = std::pair{reinterpret_cast<uint64_t>(data.data()), uint64_t(data.size())};
    const auto [upload, offset] = stage_bytes(data, true);
    auto gpu = upload->GetGPUVirtualAddress() + offset;
    // An earlier dispatch may have produced part of this uniform block.
    // Snapshot before binding so the same storage can also be a UAV, and
    // keep the zero padding of the 256-byte-aligned constant buffer view.
    ComPtr<ID3D12Resource> snapshot;
    auto it = shader_storage_.lower_bound(key.first);
    if (it != shader_storage_.begin()) --it;
    const auto end = key.first + key.second;
    for (; it != shader_storage_.end() && it->first < end; ++it) {
        auto &[base, storage] = *it;
        const auto start = std::max(base, key.first);
        const auto limit = std::min(end, base + storage.guest.size());
        if (!storage.shader_modified || start >= limit) continue;
        if (!snapshot) {
            constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
            const auto bytes = (data.size() + alignment - 1) / alignment * alignment;
            if (!constant_snapshot_busy_ && bytes <= D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16u) {
                // Buffers decay to COMMON after execution. The full copy below
                // promotes the buffer to COPY_DEST and replaces all padding.
                if (!constant_snapshot_ || constant_snapshot_->GetDesc().Width != bytes)
                    constant_snapshot_ = buffer(bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
                snapshot = constant_snapshot_;
                constant_snapshot_busy_ = true;
            } else {
                snapshot = buffer(bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
            }
            list_.call<&GraphicsList::CopyBufferRegion>(snapshot.Get(), 0, upload, offset, bytes);
        }
        const auto previous = storage.state;
        transition(storage, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_.call<&GraphicsList::CopyBufferRegion>(snapshot.Get(), start - key.first, storage.gpu.Get(),
                                                    storage.prefix + start - base, limit - start);
        transition(storage, previous);
    }
    if (snapshot) {
        transition(snapshot.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        gpu = snapshot->GetGPUVirtualAddress();
        if (snapshot.Get() != constant_snapshot_.Get()) temporary_.push_back(std::move(snapshot));
    }
    return constant_uploads_.emplace(key, {gpu});
}

void trace_bytes(std::span<const std::byte> data, size_t limit = 96)
{
    for (auto value : data.first(std::min(data.size(), limit)))
        std::fprintf(stderr, "%02x", std::to_integer<unsigned>(value));
    std::fputc('\n', stderr);
}

void append_bindings(std::vector<GuestBinding> &bindings, int stage, const GraphicsShader *shader,
                     bool read_only_storage = false)
{
    for (const auto &binding : shader->bindings) {
        bindings.push_back({binding, shader, stage});
        bindings.back().read_only_storage = read_only_storage && binding.kind == DMSH_VK_KIND_SBUF;
        if ((binding.kind == DMSH_VK_KIND_TEX || binding.kind == DMSH_VK_KIND_TEX_UBO) && binding.skind) {
            auto sampler = binding;
            sampler.kind = binding.skind;
            sampler.reg = binding.sreg;
            sampler.off = binding.soff;
            bindings.push_back({sampler, shader, stage, &binding});
        }
    }
    if (has_physical_stores(*shader)) {
        if (stage != NVN_SHADER_STAGE_VERTEX ||
            std::ranges::none_of(shader->bindings, [](const auto &binding) { return binding.kind == DMSH_VK_KIND_GMEM_LOG; }))
            throw std::runtime_error("Unsupported NVN physical storage stage or access");
        dmsh_vk_bind log{};
        log.kind = DMSH_VK_KIND_GMEM_LOG;
        log.set = physical_store_register_space;
        log.count = 1;
        bindings.push_back({log, shader, stage});
    }
}

BindingType binding_type(const GuestBinding &entry)
{
    if (entry.feedback_tiles) return BindingType::uav;
    const auto &binding = entry.binding;
    switch (binding.kind) {
    case DMSH_VK_KIND_CBUF: case DMSH_VK_KIND_C1: case DMSH_VK_KIND_SUPPORT:
    case DMSH_VK_KIND_DRVCB: return BindingType::cbv;
    case DMSH_VK_KIND_TEX: case DMSH_VK_KIND_TEX_UBO: return BindingType::srv;
    case DMSH_VK_KIND_SBUF:
        if (entry.read_only_storage) {
            if (binding.flags & (DMSH_VK_BF_RW | DMSH_VK_BF_ATOMIC))
                throw std::runtime_error("Writable DXIL shader storage cannot use a raw SRV");
            return BindingType::srv;
        }
        return BindingType::uav;
    case DMSH_VK_KIND_UBO_PTR:
    case DMSH_VK_KIND_GMEM_MAP: case DMSH_VK_KIND_GMEM_LOG:
    case DMSH_VK_KIND_IMG: return BindingType::uav;
    case DMSH_VK_KIND_SAMP_TEX: case DMSH_VK_KIND_SAMP_ID:
    case DMSH_VK_KIND_SAMP_UBO: return BindingType::sampler;
    default: throw std::runtime_error("Unsupported NVN DXIL binding kind " + std::to_string(binding.kind) +
        " register " + std::to_string(binding.binding) + " slot " + std::to_string(binding.reg) +
        " in shader " + std::string(entry.shader->name));
    }
}

bool root_constant_buffer(const GuestBinding &entry)
{
    return binding_type(entry) == BindingType::cbv &&
        (entry.direct_guest || entry.binding.kind != DMSH_VK_KIND_CBUF);
}

std::vector<D3D12_ROOT_PARAMETER> binding_parameters(GuestBindings &layout,
                                                     std::vector<D3D12_DESCRIPTOR_RANGE> &ranges)
{
    auto &bindings = layout.entries;
    ranges.reserve(bindings.size());
    std::vector<D3D12_ROOT_PARAMETER> parameters;
    const auto visibility = [](int stage) {
        if (stage == NVN_SHADER_STAGE_COMPUTE) return D3D12_SHADER_VISIBILITY_ALL;
        return stage == NVN_SHADER_STAGE_VERTEX ? D3D12_SHADER_VISIBILITY_VERTEX : D3D12_SHADER_VISIBILITY_PIXEL;
    };
    for (auto &entry : bindings) {
        const bool physical_log = entry.binding.kind == DMSH_VK_KIND_GMEM_LOG &&
            entry.binding.set == physical_store_register_space;
        if ((entry.binding.set && !physical_log && !entry.feedback_tiles) || entry.binding.count != 1)
            throw std::runtime_error("Unsupported NVN DXIL register array or space");
        if (!root_constant_buffer(entry)) continue;
        D3D12_ROOT_PARAMETER root{};
        root.ShaderVisibility = visibility(entry.stage);
        root.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        root.Descriptor = {entry.binding.binding, 0};
        entry.root = static_cast<UINT>(parameters.size());
        parameters.push_back(root);
    }
    for (const auto stage : {NVN_SHADER_STAGE_VERTEX, NVN_SHADER_STAGE_FRAGMENT, NVN_SHADER_STAGE_COMPUTE}) {
        for (const bool samplers : {false, true}) {
            const auto first = ranges.size();
            for (auto &entry : bindings) {
                if (entry.stage != stage) continue;
                const auto resource = binding_type(entry);
                if (root_constant_buffer(entry) || (resource == BindingType::sampler) != samplers) continue;
                const auto type = samplers ? D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER :
                    resource == BindingType::cbv ? D3D12_DESCRIPTOR_RANGE_TYPE_CBV :
                    resource == BindingType::srv ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV : D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                ranges.push_back({type, 1, entry.binding.binding, entry.binding.set, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND});
            }
            if (ranges.size() == first) continue;
            auto &count = samplers ? layout.samplers : layout.views;
            layout.tables.push_back({static_cast<UINT>(parameters.size()), count, samplers});
            count += static_cast<UINT>(ranges.size() - first);
            D3D12_ROOT_PARAMETER root{};
            root.ShaderVisibility = visibility(stage);
            root.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            root.DescriptorTable = {static_cast<UINT>(ranges.size() - first), ranges.data() + first};
            parameters.push_back(root);
        }
    }
    return parameters;
}

void Replay::Device::copy_compute_image(const ComputeImage &binding, bool writeback)
{
    const bool timed = gpu_pass_frame_ == presented_frames_ + 1 && gpu_timing_used_ &&
                       gpu_timing_used_ <= gpu_timing_slots - 2;
    if (timed) {
        gpu_compute_samples_.push_back({gpu_timing_used_, writeback ? 1u : 0u});
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    }
    const auto state = binding.color ? binding.color->state : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    const auto image_copy = writeback ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
    const auto storage_copy = writeback ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_TEXTURE_COPY_LOCATION image{}, storage{};
    image.pResource = binding.image;
    image.SubresourceIndex = binding.subresource;
    storage.pResource = binding.storage;
    D3D12_RESOURCE_BARRIER barriers[2]{};
    barriers[0].Type = barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition = {binding.image, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, state, image_copy};
    barriers[1].Transition = {binding.storage, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                              D3D12_RESOURCE_STATE_UNORDERED_ACCESS, storage_copy};
    list_->ResourceBarrier(2, barriers);
    list_->CopyTextureRegion(writeback ? &image : &storage, 0, 0, 0, writeback ? &storage : &image, nullptr);
    for (auto &barrier : barriers)
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    std::swap(barriers[0], barriers[1]);
    list_->ResourceBarrier(2, barriers);
    if (timed)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    if (writeback && binding.color) binding.color->mark_written(binding.subresource);
}

void Replay::Device::writeback_compute_images(std::span<const ComputeImage> images)
{
    if (images.size() < 2 || std::ranges::any_of(images.subspan(1), [&](const auto &binding) {
            return binding.image != images.front().image;
        })) {
        for (const auto &image : images) copy_compute_image(image, true);
        return;
    }
    const bool timed = gpu_pass_frame_ == presented_frames_ + 1 && gpu_timing_used_ &&
                       gpu_timing_used_ <= gpu_timing_slots - 2;
    if (timed) {
        gpu_compute_samples_.push_back({gpu_timing_used_, 1, static_cast<unsigned>(images.size())});
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    }
    constexpr auto bindings = std::tuple_size_v<decltype(ReplayState::image_handles)::value_type>;
    // The dispatch wrote separate scratch textures. Transition the common
    // destination once, copy each face or mip in binding order, then restore it.
    std::array<D3D12_RESOURCE_BARRIER, bindings + 1> barriers{};
    UINT count = 0;
    const auto add_barrier = [&](ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        auto &barrier = barriers.at(count++);
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    };
    const auto &destination = images.front();
    const auto state = destination.color ? destination.color->state : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    add_barrier(destination.image, state, D3D12_RESOURCE_STATE_COPY_DEST);
    for (const auto &binding : images)
        add_barrier(binding.storage, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->ResourceBarrier(count, barriers.data());
    for (const auto &binding : images) {
        D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
        dst.pResource = binding.image;
        dst.SubresourceIndex = binding.subresource;
        src.pResource = binding.storage;
        list_.record([dst, src](auto *list) { list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); });
        if (binding.color) binding.color->mark_written(binding.subresource);
    }
    for (auto &barrier : std::span(barriers).first(count))
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    list_->ResourceBarrier(count, barriers.data());
    if (timed)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
}

D3D12_CPU_DESCRIPTOR_HANDLE Replay::Device::bind_compute_image(
    const ReplayState &state, const GuestBinding &entry, std::vector<ComputeImage> &images)
{
    const auto &binding = entry.binding;
    if (binding.dim != 1 || !(binding.flags & DMSH_VK_BF_RW) ||
        (binding.flags & DMSH_VK_BF_ATOMIC) || binding.count != 1 || binding.reg < 0)
        throw std::runtime_error("Unsupported NVN compute image binding in " + std::string(entry.shader->name));
    const auto handle = state.image_handles.at(entry.stage).at(binding.reg);
    if (handle > UINT32_MAX) throw std::runtime_error("Invalid NVN image handle");
    const auto address = binding_address(state.texture_pool, static_cast<unsigned>(handle));
    tex_t object{};
    view_t view{};
    if (!guest_access_.texture || !guest_access_.texture(address, &object, &view))
        throw std::runtime_error("Unregistered NVN compute image");
    const bool array = object.d.target == NVN_TEXTURE_TARGET_2D_ARRAY ||
                       object.d.target == NVN_TEXTURE_TARGET_CUBEMAP ||
                       object.d.target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY;
    const unsigned layers = array ? object.L.layers : 1;
    const unsigned level = view.set_levels ? view.base_level : 0;
    const unsigned slice = view.set_layers ? view.min_layer : 0;
    if ((!array && object.d.target != NVN_TEXTURE_TARGET_2D) || object.d.samples > 1 ||
        level >= object.d.levels || slice >= layers || (!view.set_layers && layers > 1) ||
        (view.set_layers && view.nlayers != 1) ||
        (view.set_format && view.format != object.d.format))
        throw std::runtime_error("Unsupported NVN compute image layout, format " + std::to_string(object.d.format));
    const auto format = texture_format(object.d.format);
    ColorTarget *color = nullptr;
    ID3D12Resource *image = nullptr;
    if (const auto found = targets_.find(object.serial); found != targets_.end()) {
        color = &found->second;
        image = color->gpu.Get();
    } else {
        if (!textures_.contains(object.serial) && !prepared_textures_.empty()) consume_prefetch(object);
        if (!textures_.contains(object.serial))
            add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height,
                        object.d.levels, 0, layers);
        auto &texture = textures_.at(object.serial);
        prepare_texture(texture, object);
        image = texture.gpu.Get();
    }
    const UINT subresource = level + slice * object.d.levels;
    for (const auto &old : images)
        if (old.image == image && old.subresource == subresource) return old.descriptor;

    // Expose a mip or face as the shader's single Texture2D UAV. A staging
    // image also allows inputs to keep their existing SRV and RTV layouts.
    auto desc = sampled_description(object.d.format, std::max(1u, object.d.width >> level),
                                    std::max(1u, object.d.height >> level), 1, 0, 1);
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Resource *storage = nullptr;
    const auto reusable = std::ranges::find_if(compute_image_pool_, [&](const auto &candidate) {
        return candidate.resource_format == desc.Format && candidate.uav_format == format &&
               candidate.width == desc.Width && candidate.height == desc.Height &&
               std::ranges::none_of(images, [&](const auto &bound) { return bound.storage == candidate.resource.Get(); });
    });
    if (reusable != compute_image_pool_.end()) {
        storage = reusable->resource.Get();
        reusable->last_used = pool_epoch_;
        if (timing_.active) ++timing_.compute_images_reused;
    } else {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format, D3D12_FORMAT_SUPPORT1_NONE, D3D12_FORMAT_SUPPORT2_NONE};
        if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
            !(support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE))
            throw std::runtime_error("NVN compute image format has no typed UAV store, format " +
                                     std::to_string(object.d.format));
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        ComPtr<ID3D12Resource> created;
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&created)), "Create NVN compute image UAV");
        storage = created.Get();
        constexpr uint64_t pool_limit = 64 * 1024 * 1024;
        constexpr size_t pool_entries = 48;
        const auto bytes = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
        const auto fits_pool = [&] {
            return compute_image_pool_.size() < pool_entries && bytes <= pool_limit - compute_image_pool_bytes_;
        };
        // A room transition can leave the pool full of the previous room's
        // dimensions. Only resources from completed segments can be evicted.
        while (bytes <= pool_limit && !fits_pool()) {
            const auto oldest = std::ranges::min_element(compute_image_pool_, {}, &ComputeImageStorage::last_used);
            if (oldest == compute_image_pool_.end() || oldest->last_used == pool_epoch_) break;
            compute_image_pool_bytes_ -= oldest->bytes;
            compute_image_pool_.erase(oldest);
        }
        if (fits_pool()) {
            compute_image_pool_.push_back({desc.Format, format, desc.Width, bytes, pool_epoch_, desc.Height,
                                           std::move(created)});
            compute_image_pool_bytes_ += bytes;
        } else temporary_.push_back(std::move(created));
        if (timing_.active) ++timing_.compute_images_created;
    }
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = format;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    const auto descriptor = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    device_->CreateUnorderedAccessView(storage, nullptr, &uav, descriptor);
    // Each dispatch copies the full subresource in, writes it back and leaves
    // staging in UAV state. D3D12 queue order permits reuse by the next dispatch.
    images.push_back({image, storage, color, subresource, descriptor});
    copy_compute_image(images.back(), false);
    return descriptor;
}

ID3D12Resource *Replay::Device::prepare_sampled_slice(const D3D12_RESOURCE_DESC &shape)
{
    const SampledSliceShape key{shape.Format, shape.Width, shape.Height, shape.MipLevels,
                                shape.Layout, shape.Alignment};
    bool retain = false;
    uint64_t bytes = 0;
    if (pool_sampled_slices_) {
        // The epoch advances at submission. Replay opens the next segment
        // after the fence, so each in-flight copy keeps an independent image.
        for (auto &entry : sampled_slices_) {
            if (entry.last_used == pool_epoch_ || entry.shape != key) continue;
            entry.last_used = pool_epoch_;
            transition(entry.resource.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            if (timing_.profile_gpu) ++timing_.sampled_slice_reuses;
            return entry.resource.Get();
        }
        constexpr uint64_t budget = 32u << 20;
        constexpr size_t max_slices = 24;
        bytes = device_->GetResourceAllocationInfo(0, 1, &shape).SizeInBytes;
        if (bytes && bytes <= budget) {
            while (sampled_slice_bytes_ + bytes > budget || sampled_slices_.size() >= max_slices) {
                const auto oldest = std::ranges::min_element(sampled_slices_, {}, &SampledSlice::last_used);
                if (oldest->last_used == pool_epoch_) break;
                sampled_slice_bytes_ -= oldest->bytes;
                sampled_slices_.erase(oldest);
            }
            retain = sampled_slice_bytes_ + bytes <= budget && sampled_slices_.size() < max_slices;
        }
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    ComPtr<ID3D12Resource> layer;
    const auto initial = retain ? D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COPY_DEST;
    check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &shape,
              initial, nullptr, IID_PPV_ARGS(&layer)), "Create NVN 2D view of array slice");
    auto *resource = layer.Get();
    if (retain) {
        // Start and end fully recorded copies in the same persistent state.
        // A rejected, unsubmitted list leaves the resource in its initial state.
        sampled_slices_.push_back({key, std::move(layer), bytes, pool_epoch_});
        sampled_slice_bytes_ += bytes;
        transition(resource, initial, D3D12_RESOURCE_STATE_COPY_DEST);
    } else {
        temporary_.push_back(std::move(layer));
    }
    return resource;
}

bool Replay::Device::bind_guest_resources(const GuestBindings &layout,
                                          const ReplayState &state, int base_instance,
                                          const p_dispatch *dispatch, bool trace_inputs,
                                          std::vector<ComputeImage> *images, DepthTarget *read_only_depth,
                                          unsigned color_slots, bool writes_tiles, ColorTarget *overwrite,
                                          GatherMatch *gather)
{
    const auto started = timing_.now();
    // The descriptor shortcut has no record of the selected mip or view type.
    const bool cache_sampled = !gather && reuse_sampled_views_ && !tracing_frame() && !scene_.resolving;
    const bool sample = measure_binding_cost_ && timing_.active && presented_frames_ % 16 == 0;
    const auto &bindings = layout.entries;
    auto *descriptors = layout.tables.empty() ? nullptr : &reserve_descriptors(layout.views, layout.samplers);
    const auto first_view = descriptors ? descriptors->views_used : 0;
    const auto first_sampler = descriptors ? descriptors->samplers_used : 0;
    view_sources_.clear();
    sampler_sources_.clear();
    view_sources_.reserve(layout.views);
    sampler_sources_.reserve(layout.samplers);
    const auto add_raw_uav = [&](Buffer *source, uint64_t offset, uint64_t bytes) {
        const auto id = source ? reinterpret_cast<uintptr_t>(source->gpu.Get()) : 0;
        auto [cached, fresh] = uav_descriptors_.try_emplace(std::tuple{id, offset, bytes});
        if (fresh) {
            cached->second = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            bind_raw_uav(source, offset, bytes, cached->second);
        }
        view_sources_.push_back(cached->second);
    };
    const auto bound_depth = !dispatch && state.depth.serial ? depth_targets_.find(state.depth.serial)
                                                             : depth_targets_.end();
    const ColorTarget *depth_source = bound_depth != depth_targets_.end() ? &bound_depth->second->second : nullptr;
    // Only use the last confirmed resolve size on matching geometry. Ignore
    // the first frame, resolution transitions and passes without depth tests.
    const bool scene_sampling = (sgsr_lod_ || sgsr_af_) && sgsr_width_ &&
        sgsr_resolve_frame_ + 1 == presented_frames_ && depth_source && !state.depth.level &&
        state.depth_stencil.dt && state.depth_stencil.df != NVN_DEPTH_FUNC_ALWAYS &&
        depth_source->width(0) == sgsr_width_ && depth_source->height(0) == sgsr_height_ &&
        state.region.viewport.n == 1 && state.region.viewport.v[0][2] == sgsr_width_ &&
        state.region.viewport.v[0][3] == sgsr_height_;
    std::map<ColorTarget *, ID3D12Resource *> sampled_feedback;
    // Multiple bindings can read the same mip chain with different SRVs.
    // Limit reuse to ordinary textures within this draw or dispatch.
    struct LayerCopy {
        ID3D12Resource *source, *copy;
        uint64_t serial;
        unsigned slice, base, levels, plane;
    } last_layer{};
    std::vector<ID3D12Resource *> draw_storage;
    std::vector<NVNbufferRange> storage_writes;
    const auto sample_attachment = [&](ColorTarget &source, bool feedback) {
        if (feedback && !dispatch) {
            auto [entry, inserted] = sampled_feedback.try_emplace(&source);
            if (inserted) {
                // NVN orders texture reads of earlier fragment writes at a
                // barrier. Consecutive draws sampling the same MRT can use
                // the group's initial snapshot until that visibility point.
                if (group_feedback_ && state.target_count > 1 &&
                    &source != depth_source && source.mips == 1 && source.slices == 1) {
                    const auto cached = prior_feedback_.find(&source);
                    if (cached != prior_feedback_.end()) {
                        // An occluded first reader left the source untouched. Fill
                        // the missing snapshot before any later reader can use it.
                        if (conditional_feedback_) copy_visible_feedback(true);
                        return entry->second = cached->second;
                    }
                }
                if (tracing_frame())
                    std::fprintf(stderr, "[nvn] Feedback %ux%u mips %u slices %u depth %d mask %#x dw %d st %d\n",
                                 source.width(0), source.height(0), unsigned(source.mips), unsigned(source.slices),
                                 &source == depth_source, state.channels.mask, int(state.depth_stencil.dw),
                                 int(state.depth_stencil.st));
                if (overwrite == &source) entry->second = rotate_feedback(source);
                if (!entry->second) entry->second = copy_feedback(source);
            }
            return entry->second;
        }
        transition(source, &source == read_only_depth ? sampled_depth_read : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
        return source.gpu.Get();
    };
    const auto color_feedback = [&](uint64_t serial) {
        for (unsigned i = 0; i < state.target_count; ++i)
            if (state.colors[i].serial == serial && (color_slots & (1u << i))) return true;
        // Preserve the snapshot visible to this group until its next barrier.
        if (!prior_feedback_.empty() && state.target_count > 1) {
            const auto source = targets_.find(serial);
            if (source != targets_.end() && prior_feedback_.contains(&source->second)) return true;
        }
        return false;
    };
    for (UINT i = 0; i < bindings.size(); ++i) {
        const auto &entry = bindings[i];
        const auto &binding = entry.binding;
        const auto resource = binding_type(entry);
        const bool root_cbv = root_constant_buffer(entry);
        struct BindingSample {
            FrameTiming &timing;
            bool active;
            unsigned index;
            int64_t start;
            ~BindingSample()
            {
                if (!active) return;
                timing.binding_bucket_cost[index] += timing.now() - start;
                ++timing.binding_bucket_calls[index];
            }
        };
        unsigned bucket = 0;
        if (sample && !root_cbv) {
            switch (resource) {
            case BindingType::cbv: bucket = 1; break;
            case BindingType::uav: bucket = 2; break;
            case BindingType::srv: bucket = 3; break;
            case BindingType::sampler: bucket = 4; break;
            }
        }
        BindingSample binding_sample{timing_, sample, bucket, sample ? timing_.now() : 0};
        if (root_cbv && !entry.direct_guest) {
            D3D12_GPU_VIRTUAL_ADDRESS gpu;
            if (binding.kind == DMSH_VK_KIND_SUPPORT) {
                const uint32_t alpha_func = state.color.alpha_func;
                const auto key = (uint64_t(alpha_func) << 32) | std::bit_cast<uint32_t>(state.alpha_ref);
                auto [cached, fresh] = support_uploads_.try_emplace(key);
                if (fresh) {
                    std::array<float, 348> support{};
                    support[0] = state.alpha_ref;
                    support[1] = std::bit_cast<float>(alpha_func);
                    for (size_t scale = 48; scale < support.size(); scale += 4) support[scale] = 1.f;
                    cached->second = upload_bytes(std::as_bytes(std::span(support)), true);
                }
                gpu = cached->second;
            } else if (binding.kind == DMSH_VK_KIND_DRVCB) {
                if (binding.reg != 0) throw std::runtime_error("Unsupported NVN DXIL driver constant bank");
                auto &cached = driver_uploads_.at(entry.stage);
                const auto &storage = state.storage_buffers.at(entry.stage);
                // For a fixed graphics stage only these fields vary. Keep
                // rebinding the root address across command list changes.
                if (!dispatch && cached.address && cached.graphics && cached.base_instance == base_instance &&
                    std::memcmp(cached.storage.data(), storage.data(), storage.size() * sizeof(NVNbufferRange)) == 0) {
                    list_.call<&GraphicsList::SetGraphicsRootConstantBufferView>(entry.root, cached.address);
                    continue;
                }
                std::array<std::byte, DMSH_DRV_SIZE> driver{};
                const auto write_ranges = [&](size_t base, const auto &ranges) {
                    for (size_t slot = 0; slot < ranges.size(); ++slot) {
                        const auto &range = ranges[slot];
                        const auto size = static_cast<uint32_t>(range.size);
                        auto *row = driver.data() + base + DMSH_C0_ROW * slot;
                        std::memcpy(row, &range.address, sizeof(range.address));
                        std::memcpy(row + sizeof(range.address), &size, sizeof(size));
                    }
                };
                const unsigned base = dispatch ? DMSH_C0_SSBO_CS : entry.stage == NVN_SHADER_STAGE_VERTEX ?
                    DMSH_C0_SSBO_VS : DMSH_C0_SSBO_PS;
                write_ranges(base, storage);
                cached.graphics = !dispatch;
                if (dispatch) {
                    const int counts[]{dispatch->x, dispatch->y, dispatch->z};
                    std::memcpy(driver.data() + DMSH_C0_DISPATCH, counts, sizeof(counts));
                    if (entry.shader->nvn2)
                        std::memcpy(driver.data() + DMSH_C0_DISPATCH_NVN2, counts, sizeof(counts));
                    write_ranges(DMSH_C0_CS_UBO, state.uniform_buffers[entry.stage]);
                } else {
                    constexpr float max_point_size = 2047.f;
                    cached.storage = storage;
                    cached.base_instance = base_instance;
                    std::memcpy(driver.data() + DMSH_C0_POINT_SIZE, &max_point_size, sizeof(max_point_size));
                    std::memcpy(driver.data() + DMSH_C0_BASE_INSTANCE, &base_instance, sizeof(base_instance));
                    if (entry.stage == NVN_SHADER_STAGE_FRAGMENT) driver[DMSH_C0_SAMPLE_TABLE] = std::byte{0x88};
                }
                // On ARM64 the library's std::byte array comparison walks
                // this entire driver block one byte at a time on a hit.
                if (!cached.address || std::memcmp(cached.data.data(), driver.data(), driver.size()) != 0) {
                    cached.address = upload_bytes(driver, true);
                    cached.data = driver;
                }
                gpu = cached.address;
            } else {
                const auto data = entry.shader->constants;
                const auto *cached = constant_uploads_.lookup({reinterpret_cast<uint64_t>(data.data()), data.size()});
                gpu = cached ? cached->gpu : create_constant(data).gpu;
            }
            if (dispatch) list_.call<&GraphicsList::SetComputeRootConstantBufferView>(entry.root, gpu);
            else list_.call<&GraphicsList::SetGraphicsRootConstantBufferView>(entry.root, gpu);
            continue;
        }

        if (resource == BindingType::cbv) {
            auto range = state.uniform_buffers.at(entry.stage).at(binding.reg);
            if (range.size > D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16u)
                throw std::runtime_error("Invalid NVN constant buffer size");
            if (binding.kind == DMSH_VK_KIND_CBUF)
                range.size = constant_snapshot_size(range.size, binding.bytes, entry.direct_guest);
            if (!range.address || !range.size) {
                if (entry.direct_guest) {
                    static constexpr std::array<std::byte, 256> zero{};
                    const auto *cached = constant_uploads_.lookup({reinterpret_cast<uint64_t>(zero.data()), zero.size()});
                    list_.call<&GraphicsList::SetGraphicsRootConstantBufferView>(
                        entry.root, cached ? cached->gpu : create_constant(zero).gpu);
                    continue;
                }
                if (!null_cbv_.ptr) {
                    null_cbv_ = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    device_->CreateConstantBufferView(nullptr, null_cbv_);
                }
                view_sources_.push_back(null_cbv_);
                continue;
            }
            // The view belongs to this exact snapshot. Overlapping writes
            // invalidate both together without modifying earlier draws.
            auto *upload = constant_uploads_.lookup({range.address, range.size});
#ifdef NVN_D3D12_FSR3
            if (temporal_requested_ && !scene_pairs_.empty() && depth_source && entry.stage == NVN_SHADER_STAGE_VERTEX &&
                binding.reg <= 1 && range.size >= 176 && !state.depth.level && !state.depth.slice &&
                state.near_minus_w && !state.region.lower_left && state.region.depth.n == 0 &&
                state.region.depth.f == 1 &&
                bound_depth->second->second.layout.sampled == DXGI_FORMAT_R32_FLOAT) {
                SceneCamera camera;
                if (camera.read(guest_bytes(range.address, 176))) {
                    scene_.cameras[state.depth.serial] = camera;
                    if (trace_inputs)
                        std::fprintf(stderr,"[nvn] Scene camera depth %llu GL %d lower-left %d range %f %f\n",
                            (unsigned long long)state.depth.serial, state.near_minus_w, state.region.lower_left,
                            state.region.depth.n, state.region.depth.f);
                }
            }
#endif
            const bool trace = trace_inputs && entry.stage == NVN_SHADER_STAGE_VERTEX;
            if (!upload || (!entry.direct_guest && !upload->view.ptr) || trace) {
                const auto data = guest_bytes(range.address, range.size);
                if (trace) {
                    std::fprintf(stderr, "[nvn]     Vertex UBO %d: ", binding.reg);
                    // Include both the view and the full projection matrix.
                    trace_bytes(data, 256);
                }
                if (!upload) upload = &create_constant(data);
            }
            if (entry.direct_guest) {
                list_.call<&GraphicsList::SetGraphicsRootConstantBufferView>(entry.root, upload->gpu);
                continue;
            }
            if (!upload->view.ptr) {
                // Bound dynamic indexing to the zero-padded allocation.
                constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
                D3D12_CONSTANT_BUFFER_VIEW_DESC desc{
                    upload->gpu, (static_cast<UINT>(range.size) + alignment - 1) & ~(alignment - 1)};
                upload->view = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                device_->CreateConstantBufferView(&desc, upload->view);
            }
            view_sources_.push_back(upload->view);
            continue;
        }
        if (entry.feedback_tiles) {
            if (!feedback_tiles_.gpu) {
                const std::array<uint64_t, tile_count> zero{};
                feedback_tiles_ = initialized_uav(tile_bytes, std::as_bytes(std::span(zero)));
            }
            add_raw_uav(&feedback_tiles_, 0, tile_bytes);
            continue;
        }
        if (binding.kind == DMSH_VK_KIND_GMEM_MAP || binding.kind == DMSH_VK_KIND_GMEM_LOG) {
            if (binding.kind == DMSH_VK_KIND_GMEM_MAP)
                add_raw_uav(&physical_map_, 0, DMSH_GMEM_MAP_ENTRY);
            else if (binding.set == physical_store_register_space)
                add_raw_uav(&physical_writes_, 0, physical_store_bytes);
            else
                add_raw_uav(&physical_flags_, 0, sizeof(uint32_t));
            continue;
        }
        const bool raw_srv = entry.read_only_storage;
        if (resource == BindingType::uav || raw_srv) {
            if (binding.kind == DMSH_VK_KIND_IMG) {
                if (!images) throw std::runtime_error("NVN writable images require a compute dispatch");
                view_sources_.push_back(bind_compute_image(state, entry, *images));
                continue;
            }
            const auto &range = binding.kind == DMSH_VK_KIND_UBO_PTR ?
                state.uniform_buffers.at(entry.stage).at(binding.reg) :
                state.storage_buffers.at(entry.stage).at(binding.reg);
            const auto align = entry.shader->ssbo_align;
            const uint64_t prefix = align && range.size ? range.address & (align - 1) : 0;
            const auto view_size = range.size + prefix;
            if (view_size < range.size || view_size % 4 || view_size / 4 > UINT32_MAX)
                throw std::runtime_error("Invalid NVN shader storage size");
            Buffer *source = nullptr;
            uint64_t offset = 0;
            if (range.address && range.size) {
                auto &storage = shader_storage(range.address, range.size, prefix, offset);
                if (offset % D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT)
                    throw std::runtime_error("Unaligned NVN shader storage view");
                source = &storage;
                const auto requested = raw_srv ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                const bool first = std::find(draw_storage.begin(), draw_storage.end(), storage.gpu.Get()) ==
                                   draw_storage.end();
                if (!first && storage.state != requested)
                    throw std::runtime_error("One draw uses the same NVN storage as both SRV and UAV");
                const bool write = binding.flags & (DMSH_VK_BF_RW | DMSH_VK_BF_ATOMIC);
                if (!raw_srv && storage.order.bind(first, storage.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS, write)) {
                    D3D12_RESOURCE_BARRIER barrier{};
                    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                    barrier.UAV.pResource = storage.gpu.Get();
                    list_.record([value = barrier](auto *list) { list->ResourceBarrier(1, &value); });
                }
                if (first) {
                    transition(storage, requested);
                    draw_storage.push_back(storage.gpu.Get());
                }
                if (binding.flags & DMSH_VK_BF_RW) storage_writes.push_back(range);
                if ((binding.flags & DMSH_VK_BF_RW) && !storage.shader_modified) {
                    const auto base = reinterpret_cast<uint64_t>(storage.guest.data());
                    if (!guest_access_.writable || !guest_access_.writable(base, storage.guest.size()))
                        throw std::runtime_error("Unwritable NVN shader storage range");
                    if (!storage.readback && (!pool_storage_ || storage.storage_bytes() > storage_page_size)) {
                        ++timing_.storage_readbacks;
                        storage.readback = buffer(storage.storage_bytes(), D3D12_HEAP_TYPE_READBACK,
                                                  D3D12_RESOURCE_STATE_COPY_DEST);
                        // Keep the mapping for this exact-size pool entry's lifetime.
                        // The CPU only reads after the final segment fence.
                        check(storage.readback->Map(0, nullptr, &storage.storage_readback),
                              "Map shader storage readback");
                    }
                    storage.shader_modified = true;
                }
            }
            if (raw_srv) {
                const uintptr_t id = source ? reinterpret_cast<uintptr_t>(source->gpu.Get()) : 0;
                auto [cached, fresh] = raw_srv_descriptors_.try_emplace(std::tuple{id, offset, view_size});
                if (fresh) {
                    cached->second = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
                    view.Format = DXGI_FORMAT_R32_TYPELESS;
                    view.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    view.Buffer.FirstElement = offset / 4;
                    view.Buffer.NumElements = source ? static_cast<UINT>(view_size / 4) : 1;
                    view.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
                    device_->CreateShaderResourceView(source ? source->gpu.Get() : nullptr, &view, cached->second);
                }
                view_sources_.push_back(cached->second);
            } else {
                add_raw_uav(source, offset, view_size);
            }
            continue;
        }
        const auto uniform_word = [this, &state, &entry](int slot, unsigned offset) -> uint32_t {
            if (slot < 0 || static_cast<size_t>(slot) >= state.uniform_buffers[entry.stage].size()) return 0;
            const auto &range = state.uniform_buffers[entry.stage][slot];
            if (!range.address || (range.size && uint64_t(offset) + sizeof(uint32_t) > range.size) ||
                range.address > UINT64_MAX - offset) return 0;
            return read_payload<uint32_t>(guest_bytes(range.address + offset, sizeof(uint32_t)));
        };
        const auto *combined = entry.combined ? entry.combined : &binding;
        uint32_t packed = 0;
        if (combined->kind == DMSH_VK_KIND_TEX_UBO && combined->skind == DMSH_VK_KIND_SAMP_UBO &&
            !(combined->flags & DMSH_VK_BF_SAMP_RAW)) {
            const auto word = uniform_word(combined->reg, combined->off);
            // Separate handle words can arrive in either order in the reflection.
            if (!(word & 0xfffff)) packed = word | uniform_word(combined->sreg, combined->soff);
        }
        uint32_t handle;
        switch (binding.kind) {
        case DMSH_VK_KIND_TEX_UBO:
            handle = packed ? packed : uniform_word(binding.reg, binding.off);
            break;
        case DMSH_VK_KIND_SAMP_UBO:
            handle = packed ? packed : uniform_word(binding.reg, binding.off);
            if (binding.flags & DMSH_VK_BF_SAMP_RAW) handle = (handle & 0xfff) << 20;
            break;
        case DMSH_VK_KIND_SAMP_ID:
            handle = uint32_t(binding.reg) << 20;
            break;
        default:
            handle = static_cast<uint32_t>(state.texture_handles.at(entry.stage).at(binding.reg));
            // The GPU exposes image slots in the texture table starting at
            // slot 32. A shader can query a bound image's dimensions there.
            if (binding.kind == DMSH_VK_KIND_TEX && binding.reg >= 32 &&
                static_cast<size_t>(binding.reg - 32) < state.image_handles[entry.stage].size()) {
                const auto image_handle = state.image_handles[entry.stage][binding.reg - 32];
                if (image_handle) handle = static_cast<uint32_t>(image_handle);
            }
            break;
        }
        if (resource == BindingType::srv) {
            const auto texture_id = handle & 0xfffff;
            const auto address = texture_id || state.texture_pool.pool ? binding_address(state.texture_pool, texture_id) : 0;
            SampledBinding *remember = nullptr;
            if (cache_sampled) {
                // Pool registrations and CPU descriptor slots remain stable within a segment.
                const auto index = (address >> 5) ^ (address >> 19) ^ (binding.dim * 31u);
                remember = &sampled_bindings_[index % sampled_bindings_.size()];
                if (remember->epoch == sampled_binding_epoch_ && remember->address == address &&
                    remember->dimension == binding.dim) {
                    const bool feedback = remember->attachment && !dispatch &&
                        (remember->depth ? remember->attachment == depth_source && depth_source != read_only_depth
                                         : color_feedback(remember->serial));
                    // An attachment may become a feedback source between draws.
                    if (!feedback) {
                        if (remember->attachment)
                            sample_attachment(*remember->attachment, false);
                        view_sources_.push_back(remember->descriptor);
                        ++timing_.sampled_descriptor_hits;
                        continue;
                    }
                }
            }
            tex_t object{};
            view_t view{};
            const auto bind_null_texture = [&] {
                D3D12_SHADER_RESOURCE_VIEW_DESC empty{};
                empty.Format = binding.dim & DMSH_VK_DIM_UINT ? DXGI_FORMAT_R32_UINT :
                               binding.dim & DMSH_VK_DIM_SINT ? DXGI_FORMAT_R32_SINT : DXGI_FORMAT_R32_FLOAT;
                empty.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                switch (binding.dim & (DMSH_VK_DIM_MASK | DMSH_VK_DIM_ARRAY | DMSH_VK_DIM_MS)) {
                case 1:
                    empty.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    empty.Texture2D.MipLevels = 1;
                    break;
                case 1 | DMSH_VK_DIM_ARRAY:
                    empty.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                    empty.Texture2DArray = {0, 1, 0, 1, 0, 0};
                    break;
                case 2:
                    empty.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                    empty.Texture3D.MipLevels = 1;
                    break;
                case 3:
                    empty.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                    empty.TextureCube.MipLevels = 1;
                    break;
                case 3 | DMSH_VK_DIM_ARRAY:
                    empty.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                    empty.TextureCubeArray = {0, 1, 0, 1, 0};
                    break;
                default: throw std::runtime_error("Unsupported null NVN texture dimension " + std::to_string(binding.dim));
                }
                const auto descriptor = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                device_->CreateShaderResourceView(nullptr, &empty, descriptor);
                view_sources_.push_back(descriptor);
            };
            if (!address || !guest_access_.texture || !guest_access_.texture(address, &object, &view)) {
                if (texture_id)
                    throw std::runtime_error("Unregistered NVN texture " + std::to_string(texture_id) +
                    " at binding " + std::to_string(binding.binding) + " slot " + std::to_string(binding.reg) +
                    " offset " + std::to_string(binding.off) + " dimension " + std::to_string(binding.dim) +
                    " in shader " + std::string(entry.shader->name));
                bind_null_texture();
                continue;
            }
            if (tracing_frame())
                std::fprintf(stderr, "[nvn]   SRV %u texture #%llu format %d\n", binding.binding,
                             static_cast<unsigned long long>(object.serial), object.d.format);
            if (scene_.resolving && entry.stage == NVN_SHADER_STAGE_FRAGMENT && binding.binding == 257)
                scene_.color = object.serial;
            const unsigned base_level = view.set_levels ? view.base_level : 0;
            const unsigned available_levels = base_level < object.d.levels ? object.d.levels - base_level : 0;
            const unsigned levels = view.set_levels && view.nlevels ?
                std::min(available_levels, unsigned(view.nlevels)) : available_levels;
            const bool volume = object.d.target == NVN_TEXTURE_TARGET_3D;
            const bool cube = object.d.target == NVN_TEXTURE_TARGET_CUBEMAP;
            const bool cube_array = object.d.target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY;
            const bool array = object.d.target == NVN_TEXTURE_TARGET_2D_ARRAY;
            const unsigned slices = cube || cube_array || array ? object.L.layers : 1;
            const unsigned first_slice = view.set_layers ? view.min_layer : 0;
            const unsigned slice_count = view.set_layers && view.nlayers ? view.nlayers :
                first_slice < slices ? slices - first_slice : 0;
            // Like the Vulkan sampler, a reflected Texture2D selects the first
            // layer of the registered range even without an explicit 2D view.
            // Validate the full range below before copying the selected mip chain.
            const bool reflected_2d = (binding.dim & (DMSH_VK_DIM_MASK | DMSH_VK_DIM_ARRAY)) == 1;
            const bool slice_2d = (array && reflected_2d &&
                                   (!view.set_target || view.target == NVN_TEXTURE_TARGET_2D_ARRAY ||
                                    view.target == NVN_TEXTURE_TARGET_2D)) ||
                                  ((array || cube || cube_array) && view.set_target &&
                                   view.target == NVN_TEXTURE_TARGET_2D && slice_count == 1);
            const bool cube_view = array && view.set_target &&
                (view.target == NVN_TEXTURE_TARGET_CUBEMAP || view.target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY) &&
                first_slice % 6 == 0 && slice_count % 6 == 0 && object.d.width == object.d.height;
            const auto shader_dimension = binding.dim & DMSH_VK_DIM_MASK;
            if (volume && reflected_2d && !view.set_layers &&
                (!view.set_target || view.target == NVN_TEXTURE_TARGET_3D)) {
                // A volume left in a plain Texture2D slot has no matching SRV.
                // Use the Android unbound read, keeping explicit slice views separate.
                static std::atomic_flag noted;
                if (!noted.test_and_set())
                    std::fprintf(stderr, "[nvn] 2D binding fallback: shader %.*s slot %u texture %u is 3D\n",
                                 int(entry.shader->name.size()), entry.shader->name.data(),
                                 unsigned(binding.reg), texture_id);
                bind_null_texture();
                continue;
            }
            if ((object.d.target == NVN_TEXTURE_TARGET_2D || array) &&
                (shader_dimension == 2 || (shader_dimension == 3 &&
                    (slice_count < 6 || object.d.width != object.d.height)))) {
                // Like Vulkan and Metal, read a 2D placeholder as zero in a volume or cube slot.
                static std::atomic_flag noted;
                if (!noted.test_and_set())
                    std::fprintf(stderr, "[nvn] %s binding fallback: shader %.*s slot %u texture %u is 2D\n",
                                 shader_dimension == 2 ? "3D" : "cube",
                                 int(entry.shader->name.size()), entry.shader->name.data(),
                                 unsigned(binding.reg), texture_id);
                bind_null_texture();
                continue;
            }
            if ((!volume && !cube && !cube_array && !array && object.d.target != NVN_TEXTURE_TARGET_2D) ||
                (volume && !object.d.depth) ||
                object.d.samples > 1 || !levels ||
                !slice_count || first_slice >= slices || slice_count > slices - first_slice ||
                (cube && !slice_2d && (first_slice || slice_count != 6)) ||
                (cube_array && !slice_2d && (first_slice % 6 || slice_count % 6)) ||
                // A registration can name another target for an ordinary 2D
                // image. Its actual sampled shape comes from the DXIL binding.
                (object.d.target != NVN_TEXTURE_TARGET_2D && view.set_target &&
                 view.target != object.d.target && !slice_2d && !cube_view) ||
                (view.set_format && view.format != object.d.format &&
                 !(object.d.format == NVN_FORMAT_RGBA8 && view.format == NVN_FORMAT_RGBA8_SRGB &&
                   targets_.contains(object.serial)))) {
                char text[270];
                std::snprintf(text, sizeof(text),
                    "Unsupported NVN DXIL sampled texture view #%llu, format %d, target %d, %ux%u, mips %u, samples %d, view format %d target %d, base mip %d count %d, layer %d count %d, reflected dimension %u",
                    static_cast<unsigned long long>(object.serial), object.d.format, object.d.target,
                    object.d.width, object.d.height, object.d.levels, object.d.samples, view.set_format ? int(view.format) : -1,
                    view.set_target ? int(view.target) : -1,
                    view.set_levels ? int(view.base_level) : -1, view.nlevels,
                    view.set_layers ? int(view.min_layer) : -1, view.nlayers, unsigned(binding.dim));
                throw std::runtime_error(text);
            }
            ID3D12Resource *image;
            ColorTarget *sampled_attachment = nullptr;
            ID3D12Resource *ordinary_texture = nullptr;
            bool sampled_depth = false;
            DXGI_FORMAT sampled_format = DXGI_FORMAT_UNKNOWN;
            if (auto attachment = targets_.find(object.serial); attachment != targets_.end()) {
                auto *source = &attachment->second;
                if (source->block_target) {
                    auto &sampled = textures_.at(object.serial);
                    if (source->blocks_dirty) transfer_blocks(*source, sampled, true);
                    image = sampled.gpu.Get();
                    remember = nullptr;
                } else {
                    const bool feedback = color_feedback(object.serial);
                    sampled_attachment = source;
                    if (feedback && !dispatch) remember = nullptr;
                    // GetDimensions needs a matching SRV, but never publish its
                    // backing allocation as a snapshot with valid pixels.
                    if (feedback && !dispatch && entry.shader->dimensions_only &&
                        source->mips == 1 && source->slices == 1 && !source->volume)
                        image = copy_feedback(*source, true);
                    else
                        image = sample_attachment(*source, feedback);
                }
            } else if (auto attachment = depth_targets_.find(object.serial); attachment != depth_targets_.end()) {
                auto &source = attachment->second->second;
                sampled_attachment = &source;
                sampled_depth = true;
                const bool feedback = &source == depth_source && &source != read_only_depth;
                if (feedback) remember = nullptr;
                const bool stencil = view.set_dsmode ? view.dsmode == NVN_TEXTURE_DEPTH_STENCIL_MODE_STENCIL : object.stencil;
                if (stencil && !source.layout.stencil)
                    throw std::runtime_error("NVN shader samples stencil from a depth-only target");
                sampled_format = source.layout.sampled;
                if (stencil) {
                    sampled_format = source.layout.target == DXGI_FORMAT_D24_UNORM_S8_UINT
                        ? DXGI_FORMAT_X24_TYPELESS_G8_UINT : DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
                }
                image = sample_attachment(source, feedback);
            } else {
                if (!textures_.contains(object.serial)) {
                    if (texture_usage_) {
                        texture_usage_->sampled(object.serial);
                        if (block_usage_) block_usage_->sampled(object.serial);
                        forget_deferred(object.serial);
                    }
                    if (timing_.trace_hitches && astc_format(object.d.format) && object.d.width >= 512)
                        std::printf("[timing] Frame %llu sampling ASTC %llu %ux%u\n",
                                    (unsigned long long)presented_frames_ + 1, (unsigned long long)object.serial,
                                    unsigned(object.d.width), unsigned(object.d.height));
                    if (!prepared_textures_.empty()) consume_prefetch(object);
                    if (!textures_.contains(object.serial))
                        add_texture(object.serial, 0, object.d.format, object.d.width, object.d.height,
                                    static_cast<uint16_t>(object.d.levels), volume ? object.d.depth : 0, slices);
                }
                auto &texture = textures_.at(object.serial);
                prepare_texture(texture, object);
                image = texture.gpu.Get();
                ordinary_texture = image;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
            desc.Format = sampled_format == DXGI_FORMAT_UNKNOWN
                ? texture_format(view.set_format ? view.format : object.d.format) : sampled_format;
            const bool shader_array = (binding.dim & DMSH_VK_DIM_ARRAY) != 0;
            const auto plane = sampled_format == DXGI_FORMAT_X24_TYPELESS_G8_UINT ||
                sampled_format == DXGI_FORMAT_X32_TYPELESS_G8X24_UINT ? 1u : 0u;
            if (binding.dim & DMSH_VK_DIM_MS)
                throw std::runtime_error("Unsupported NVN DXIL multisample texture binding");
            if (shader_dimension == 2 && volume) {
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                desc.Texture3D.MostDetailedMip = base_level;
                desc.Texture3D.MipLevels = levels;
            } else if (shader_dimension == 3 && !shader_array && !volume &&
                       !first_slice && slice_count == 6 && object.d.width == object.d.height) {
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                desc.TextureCube = {base_level, levels, 0};
            } else if (shader_dimension == 3 && shader_array && !volume &&
                       first_slice % 6 == 0 && slice_count % 6 == 0 && object.d.width == object.d.height) {
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                desc.TextureCubeArray = {base_level, levels, first_slice, slice_count / 6, 0};
            } else if (shader_dimension == 1 && shader_array && !volume) {
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                desc.Texture2DArray = {base_level, levels, first_slice, slice_count, plane, 0};
            } else if (shader_dimension == 1 && !shader_array && !volume && (slices == 1 || slice_2d)) {
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                desc.Texture2D = {base_level, levels, plane, 0};
                if (slices > 1) {
                    // A Texture2D shader expects a non-array SRV. Copy the
                    // selected layer so its view keeps the original mip count.
                    if (ordinary_texture && last_layer.source == ordinary_texture &&
                        last_layer.serial == object.serial && last_layer.slice == first_slice &&
                        last_layer.base == base_level && last_layer.levels == levels && last_layer.plane == plane) {
                        image = last_layer.copy;
                    } else {
                        auto shape = image->GetDesc();
                        shape.Width = std::max<uint64_t>(1, shape.Width >> base_level);
                        shape.Height = std::max(1u, shape.Height >> base_level);
                        shape.DepthOrArraySize = 1;
                        shape.MipLevels = static_cast<UINT16>(levels);
                        shape.Flags = D3D12_RESOURCE_FLAG_NONE;
                        auto *layer = prepare_sampled_slice(shape);
                        const auto before = sampled_attachment && sampled_attachment->gpu.Get() == image
                            ? sampled_attachment->state : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
                        transition(image, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        for (unsigned mip = 0; mip < levels; ++mip) {
                            D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
                            src.pResource = image;
                            src.SubresourceIndex = (plane * slices + first_slice) * object.d.levels + base_level + mip;
                            dst.pResource = layer;
                            dst.SubresourceIndex = plane * levels + mip;
                            list_.record([dst, src](auto *list) { list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); });
                        }
                        transition(image, D3D12_RESOURCE_STATE_COPY_SOURCE, before);
                        transition(layer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
                        last_layer = {ordinary_texture, layer, object.serial, first_slice, base_level, levels, plane};
                        image = layer;
                        if (timing_.profile_gpu) ++timing_.sampled_slice_copies;
                    }
                    desc.Texture2D.MostDetailedMip = 0;
                    remember = nullptr;
                }
            } else {
                throw std::runtime_error("Incompatible NVN DXIL sampled texture dimension " +
                    std::to_string(binding.dim) + " for target " + std::to_string(object.d.target) +
                    " in shader " + std::string(entry.shader->name));
            }
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            const auto fmt = view.set_format ? view.format : object.d.format;
            const auto storage_fmt = texture_storage_format(fmt);
            const bool rgbx = (fmt >= NVN_FORMAT_RGBX8 && fmt <= NVN_FORMAT_RGBX32I) ||
                fmt == NVN_FORMAT_RGBX8_SRGB || fmt == NVN_FORMAT_BGRX8 || fmt == NVN_FORMAT_BGRX8_SRGB;
            const bool opaque = fmt == NVN_FORMAT_RGB_DXT1 || fmt == NVN_FORMAT_RGB_DXT1_SRGB ||
                fmt == NVN_FORMAT_RGB5 || (storage_fmt >= NVN_FORMAT_RGB8 && storage_fmt <= NVN_FORMAT_RGB32I) ||
                (rgbx && !view.set_swizzle && !object.set_swz);
            const bool swap_red_blue = fmt == NVN_FORMAT_RGB565 || fmt == NVN_FORMAT_RGBA4 ||
                fmt == NVN_FORMAT_RGB5 || fmt == NVN_FORMAT_RGB5A1;
            if (view.set_swizzle || object.set_swz || opaque || swap_red_blue || plane) {
                std::array<UINT, 4> swizzle{};
                for (unsigned c = 0; c < 4; ++c) {
                    auto channel = view.set_swizzle ? view.swz[c] : object.set_swz ? (object.swz >> (3 * c)) & 7 : c + 2;
                    if (channel > 5) throw std::runtime_error("Invalid NVN texture swizzle");
                    // NVN packs red low in RGB formats. DXGI packs blue low.
                    if (swap_red_blue && (channel == 2 || channel == 4)) channel = 6 - channel;
                    // Stencil occupies G in both DXGI stencil-plane views.
                    if (plane && channel >= 2) channel = channel == 2 ? 3 : channel == 5 ? 1 : 0;
                    swizzle[c] = opaque && channel == 5 ? D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1 :
                        channel < 2 ? channel + 4 : channel - 2;
                }
                desc.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
                    swizzle[0], swizzle[1], swizzle[2], swizzle[3]);
            }
            if (gather && entry.stage == NVN_SHADER_STAGE_FRAGMENT && !binding.set && binding.count == 1 &&
                desc.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2D) {
                const auto shape = image->GetDesc();
                const auto mip = desc.Texture2D.MostDetailedMip;
                gather->observe(binding.binding, std::max<UINT64>(1, shape.Width >> mip),
                                std::max(1u, shape.Height >> mip));
            }
            const SampledViewKey key{reinterpret_cast<uintptr_t>(image), object.serial,
                                     desc.Format, desc.ViewDimension, base_level, levels,
                                     first_slice, slice_count, plane, desc.Shader4ComponentMapping};
            D3D12_CPU_DESCRIPTOR_HANDLE descriptor{};
            if (retained_views_ && ordinary_texture == image)
                descriptor = retained_views_->lookup(device_.Get(), input_segment_, image, key, desc);
            if (!descriptor.ptr) {
                auto [cached, fresh] = srv_descriptors_.try_emplace(key);
                if (fresh) {
                    cached->second = cpu_views_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    device_->CreateShaderResourceView(image, &desc, cached->second);
                }
                descriptor = cached->second;
            }
            view_sources_.push_back(descriptor);
            if (remember)
                *remember = {sampled_binding_epoch_, address, binding.dim, descriptor,
                             sampled_attachment, object.serial, sampled_depth};
        } else {
            const auto sampler_id = static_cast<unsigned>(handle >> 20);
            const auto address = sampler_id || state.sampler_pool.pool ? binding_address(state.sampler_pool, sampler_id) : 0;
            // Pool registration is stable while the bridge replays the queue.
            const bool scene_filter = scene_sampling && entry.stage == NVN_SHADER_STAGE_FRAGMENT;
            auto &cache = scene_filter ? scene_samplers_ : sampler_descriptors_;
            if (const auto cached = cache.find(address); cached != cache.end()) {
                sampler_sources_.push_back(cached->second);
                continue;
            }
            samp_par state_sampler{};
            if (!address || !guest_access_.sampler || !guest_access_.sampler(address, &state_sampler)) {
                if (sampler_id)
                    throw std::runtime_error("Unregistered NVN sampler " + std::to_string(sampler_id) +
                        " at binding " + std::to_string(binding.binding) + " in shader " + std::string(entry.shader->name));
                // Optional inputs and image size queries can have no sampler.
                state_sampler.ws = state_sampler.wt = state_sampler.wr = NVN_WRAP_MODE_CLAMP_TO_EDGE;
            }
            if (state_sampler.reduction > NVN_SAMPLER_REDUCTION_MAX || !std::isfinite(state_sampler.aniso))
                throw std::runtime_error("Invalid NVN sampler reduction or anisotropy");
            const auto min = state_sampler.minf & 1 ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            const auto mag = state_sampler.magf ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            const auto mip = state_sampler.minf >= 4 ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
            D3D12_SAMPLER_DESC sampler{};
            auto reduction = D3D12_FILTER_REDUCTION_TYPE_STANDARD;
            if (state_sampler.cmp_mode) reduction = D3D12_FILTER_REDUCTION_TYPE_COMPARISON;
            else if (state_sampler.reduction == NVN_SAMPLER_REDUCTION_MIN) reduction = D3D12_FILTER_REDUCTION_TYPE_MINIMUM;
            else if (state_sampler.reduction == NVN_SAMPLER_REDUCTION_MAX) reduction = D3D12_FILTER_REDUCTION_TYPE_MAXIMUM;
            sampler.Filter = state_sampler.aniso > 1.f ? D3D12_ENCODE_ANISOTROPIC_FILTER(reduction) :
                                                        D3D12_ENCODE_BASIC_FILTER(min, mag, mip, reduction);
            sampler.AddressU = address_mode(state_sampler.ws);
            sampler.AddressV = address_mode(state_sampler.wt);
            sampler.AddressW = address_mode(state_sampler.wr);
            sampler.MipLODBias = state_sampler.lod_bias;
            sampler.MinLOD = state_sampler.lod_min;
            sampler.MaxLOD = state_sampler.minf < 2 ? 0.f : state_sampler.lod_max;
            sampler.MaxAnisotropy = static_cast<UINT>(std::clamp(state_sampler.aniso, 1.f, 16.f));
            sampler.ComparisonFunc = state_sampler.cmp_mode ? static_cast<D3D12_COMPARISON_FUNC>(state_sampler.cmp_func) :
                                                              D3D12_COMPARISON_FUNC_ALWAYS;
            if (scene_filter && reduction == D3D12_FILTER_REDUCTION_TYPE_STANDARD &&
                min == D3D12_FILTER_TYPE_LINEAR && mag == D3D12_FILTER_TYPE_LINEAR &&
                mip == D3D12_FILTER_TYPE_LINEAR && sampler.MaxLOD > sampler.MinLOD) {
                // Keep any stronger guest preference. Never sum negative biases.
                if (sgsr_lod_ && sampler.MipLODBias <= 0.f)
                    sampler.MipLODBias = std::min(sampler.MipLODBias, sgsr_bias_);
                if (sgsr_af_) {
                    sampler.Filter = D3D12_ENCODE_ANISOTROPIC_FILTER(reduction);
                    sampler.MaxAnisotropy = std::max(4u, sampler.MaxAnisotropy);
                }
                if (!sgsr_logged_) {
                    std::fprintf(stderr, "[nvn] SGSR scene sampler bias %.3f -> %.3f AF %.1f -> %u detail %u\n",
                                 state_sampler.lod_bias, sampler.MipLODBias, state_sampler.aniso,
                                 sampler.MaxAnisotropy, unsigned(sgsr_detail_ && upscale_sharpening_));
                    sgsr_logged_ = true;
                }
            }
            std::copy_n(state_sampler.border, 4, sampler.BorderColor);
            const auto descriptor = cpu_samplers_.allocate(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            device_->CreateSampler(&sampler, descriptor);
            cache.emplace(address, descriptor);
            sampler_sources_.push_back(descriptor);
        }
    }
    // Resolve all previous snapshots before reusing the predicate buffer.
    // An uninstrumented writer in this group requires the whole-image query.
    if (!writes_tiles) tile_group_ = 0;
    if (writes_tiles) {
        if (prior_feedback_.empty()) {
            transition(feedback_tiles_, D3D12_RESOURCE_STATE_COPY_DEST);
            list_.call<&GraphicsList::CopyBufferRegion>(feedback_tiles_.gpu.Get(), 0, feedback_tiles_.upload.Get(), 0, tile_bytes);
        }
        transition(feedback_tiles_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    // Start a new samples-passed interval only after resolving every input.
    // The guest counter still sums all the intervals. No CPU readback is
    // needed to decide whether this group's initial snapshots are reusable.
    if (predicate_feedback_ && prior_feedback_.empty()) {
        ++feedback_group_;
        feedback_resolved_ = false;
        if (!dispatch && counting_ && (test_feedback_ || sampled_feedback.size() >= 3)) {
            unsigned large = 0;
            const auto eligible = [&](const ColorTarget *src) {
                return src != depth_source && src->mips == 1 && src->slices == 1 && !src->volume &&
                       (test_feedback_ || (src->width(0) >= 1280 && src->height(0) >= 720));
            };
            for (const auto &entry : sampled_feedback) large += eligible(entry.first);
            if (large >= (test_feedback_ ? 1u : 3u)) {
                end_occlusion();
                feedback_query_ = samples_.end;
                feedback_query_group_ = feedback_group_;
                feedback_query_draw_ = prefix_draws_;
                if (writes_tiles && std::ranges::all_of(sampled_feedback, [](const auto &entry) {
                        return entry.first->width(0) == 1920 && entry.first->height(0) == 1080;
                    })) tile_group_ = feedback_group_;
                for (const auto &entry : sampled_feedback)
                    if (eligible(entry.first)) entry.first->feedback_group = feedback_group_;
            }
        }
    }
    // Invalidate after resolving all inputs, independent of binding order.
    conditional_feedback_ = false;
    const bool feedback = !sampled_feedback.empty();
    if (group_feedback_) prior_feedback_.swap(sampled_feedback);
    for (const auto &write : storage_writes)
        constant_uploads_.invalidate(write.address, write.size);
    const auto copy_descriptors = [&](const auto &sources, D3D12_CPU_DESCRIPTOR_HANDLE base,
                                      UINT first, UINT step, D3D12_DESCRIPTOR_HEAP_TYPE type) {
        const auto count = static_cast<UINT>(sources.size());
        if (!count) return;
        base.ptr += uint64_t(first) * step;
        device_->CopyDescriptors(1, &base, &count, count, sources.data(), nullptr, type);
    };
    if (descriptors) {
        copy_descriptors(view_sources_, descriptors->view_cpu, first_view, descriptors->view_step,
                         D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        copy_descriptors(sampler_sources_, descriptors->sampler_cpu, first_sampler, descriptors->sampler_step,
                         D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        descriptors->views_used += layout.views;
        descriptors->samplers_used += layout.samplers;
        for (const auto &table : layout.tables) {
            auto gpu = table.samplers ? descriptors->sampler_gpu : descriptors->view_gpu;
            const auto first = table.samplers ? first_sampler : first_view;
            const auto step = table.samplers ? descriptors->sampler_step : descriptors->view_step;
            gpu.ptr += uint64_t(first + table.offset) * step;
            if (dispatch) list_.call<&GraphicsList::SetComputeRootDescriptorTable>(table.root, gpu);
            else list_.call<&GraphicsList::SetGraphicsRootDescriptorTable>(table.root, gpu);
        }
    }
    timing_.binding_cost += timing_.now() - started;
    return feedback;
}

void Replay::Device::prepare_compute(GuestProgram &program)
{
    GuestBindings bindings;
    append_bindings(bindings.entries, NVN_SHADER_STAGE_COMPUTE, &program.compute);
    std::vector<D3D12_DESCRIPTOR_RANGE> ranges;
    const auto parameters = binding_parameters(bindings, ranges);
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.NumParameters = static_cast<UINT>(parameters.size());
    root.pParameters = parameters.data();
    program.compute_root = root_signature(device_.Get(), root);
    program.compute_bindings = std::move(bindings);
}

void Replay::Device::dispatch_guest(const p_dispatch &command, GuestProgram &program, const ReplayState &state)
{
    constexpr int limit = D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION;
    if (command.ind || command.x < 0 || command.y < 0 || command.z < 0 ||
        command.x > limit || command.y > limit || command.z > limit)
        throw std::runtime_error("Unsupported NVN dispatch dimensions or indirect arguments");
    if (!command.x || !command.y || !command.z) return;

    if (dispatch_prefix_due()) {
        if (timing_.trace_hitches && presented_frames_ % 120 == 0)
            std::printf("[timing] dispatch split at draw %u\n", prefix_draws_);
        submit_prefix();
    }
    const auto &shader = program.compute;
    auto &bindings = program.compute_bindings;
    if (!program.compute_pipeline) {
        if (!program.compute_root) prepare_compute(program);
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = program.compute_root.Get();
        desc.CS = {shader.code.data(), shader.code.size()};
        const auto started = timing_.now();
        const auto signature = pipeline_library_ ? GraphicsPipelineCache::compute_signature(shader) : 0;
        const auto names = GraphicsPipelineCache::compute_name(shader);
        const bool hit = pipeline_library_ &&
            pipeline_library_->load(signature, {}, names, desc, program.compute_pipeline);
        const auto status = hit ? S_OK : create_notified_pipeline(guest_access_.pipeline_creation, [&] {
            return device_->CreateComputePipelineState(&desc, IID_PPV_ARGS(&program.compute_pipeline));
        });
        if (SUCCEEDED(status) && pipeline_library_) {
            if (!hit) pipeline_library_->store(signature, program.compute_pipeline.Get());
            pipeline_library_->remember(signature, {}, names);
        }
        const auto elapsed = timing_.now() - started;
        if (hit) {
            ++timing_.pipeline_cache_hits;
            timing_.pipeline_load_cost += elapsed;
        } else {
            ++timing_.pipeline_builds;
            timing_.pipeline_cost += elapsed;
        }
        if (timing_.trace_hitches)
            std::printf("[timing] Frame %llu compute %.*s %s, ticks %lld\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        int(shader.name.size()), shader.name.empty() ? "" : shader.name.data(),
                        hit ? "hit" : "miss", static_cast<long long>(elapsed));
        if (FAILED(status)) {
            D3D12_FEATURE_DATA_D3D12_OPTIONS1 features{};
            device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &features, sizeof(features));
            std::fprintf(stderr, "[nvn] Rejected D3D12 compute shader %.*s (Int64ShaderOps: %d)\n",
                         int(shader.name.size()), shader.name.empty() ? "" : shader.name.data(), features.Int64ShaderOps);
            print_pipeline_messages(device_.Get());
            check(status, "Create guest NVN DXIL compute pipeline");
        }
    }
    prepare_storage_ranges(bindings.entries, state);
    list_.call<&GraphicsList::SetComputeRootSignature>(program.compute_root.Get());
    list_.call<&GraphicsList::SetPipelineState>(program.compute_pipeline.Get());
    std::vector<ComputeImage> images;
    bind_guest_resources(bindings, state, 0, &command, false, &images);
    const bool timed = gpu_pass_frame_ == presented_frames_ + 1 && gpu_timing_used_ &&
                       gpu_timing_used_ <= gpu_timing_slots - 2;
    if (timed) {
        std::printf("[timing] GPU compute shader %.*s groups %d,%d,%d, %zu image writes",
                    int(shader.name.size()), shader.name.data(), command.x, command.y, command.z, images.size());
        for (const auto &image : images) {
            const auto target = image.image->GetDesc();
            const auto staging = image.storage->GetDesc();
            std::printf(" [%ux%u format %u, %u layers, subresource %u]",
                        unsigned(staging.Width), staging.Height, unsigned(staging.Format),
                        target.DepthOrArraySize, image.subresource);
        }
        std::puts("");
        gpu_compute_samples_.push_back({gpu_timing_used_, 2u});
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    }
    list_.call<&GraphicsList::Dispatch>(command.x, command.y, command.z);
    if (timed)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    writeback_compute_images(images);
}

bool Replay::Device::can_use_read_only_storage(const GraphicsShader &vertex,
                                               const GraphicsShader &fragment, const ReplayState &state) const
{
    const auto unsupported = [](const auto &binding) {
        return binding.kind == DMSH_VK_KIND_GMEM_MAP || binding.kind == DMSH_VK_KIND_GMEM_LOG ||
               binding.kind == DMSH_VK_KIND_IMG;
    };
    if (std::ranges::any_of(vertex.bindings, unsupported)) return false;
    const auto &pixel_storage = state.storage_buffers[NVN_SHADER_STAGE_FRAGMENT];
    const auto &vertex_storage = state.storage_buffers[NVN_SHADER_STAGE_VERTEX];
    const auto &vertex_uniforms = state.uniform_buffers[NVN_SHADER_STAGE_VERTEX];
    struct StorageView {
        uint64_t address, size;
        ID3D12Resource *resource;
    };
    const auto view = [this](const NVNbufferRange &range) {
        const auto next = shader_storage_.upper_bound(range.address);
        if (next != shader_storage_.begin()) {
            const auto &[base, storage] = *std::prev(next);
            if (range.address - base < storage.guest.size())
                return StorageView{base, storage.guest.size(), storage.gpu.Get()};
        }
        return StorageView{range.address, range.size, nullptr};
    };
    bool found = false;
    for (const auto &binding : fragment.bindings) {
        if (unsupported(binding) || binding.kind == DMSH_VK_KIND_UBO_PTR) return false;
        if (binding.kind != DMSH_VK_KIND_SBUF) continue;
        if (binding.flags & (DMSH_VK_BF_RW | DMSH_VK_BF_ATOMIC) ||
            static_cast<size_t>(binding.reg) >= pixel_storage.size())
            return false;
        found = true;
        const auto &pixel = pixel_storage[binding.reg];
        if (!pixel.address || !pixel.size) continue;
        const auto a = view(pixel);
        for (const auto &other : vertex.bindings) {
            if (other.kind != DMSH_VK_KIND_SBUF && other.kind != DMSH_VK_KIND_UBO_PTR) continue;
            const std::span<const NVNbufferRange> ranges = other.kind == DMSH_VK_KIND_UBO_PTR
                ? std::span<const NVNbufferRange>(vertex_uniforms) : std::span<const NVNbufferRange>(vertex_storage);
            if (static_cast<size_t>(other.reg) >= ranges.size()) return false;
            const auto &range = ranges[other.reg];
            if (!range.address || !range.size) continue;
            const auto b = view(range);
            // D3D12 state applies to the entire buffer, including subranges.
            if ((a.resource && a.resource == b.resource) ||
                (a.address <= b.address ? b.address - a.address < a.size : a.address - b.address < b.size))
                return false;
        }
    }
    return found;
}

void Replay::Device::graphics_root(GuestPipeline &geometry, const GraphicsShader &vertex,
                                  const GraphicsShader &fragment, bool read_only_storage)
{
    GuestBindings bindings;
    append_bindings(bindings.entries, NVN_SHADER_STAGE_VERTEX, &vertex);
    // Root CBVs have no bounds. Both guest blocks must have proven static
    // reads within the first zero-padded upload page.
    unsigned pages = 0;
    for (const auto &entry : bindings.entries) {
        const auto &b = entry.binding;
        if (b.kind == DMSH_VK_KIND_CBUF && b.bytes == 256 && (b.binding == 1 || b.binding == 2))
            pages |= 1u << b.binding;
    }
    if (pages == 6) {
        for (auto &entry : bindings.entries) {
            const auto &b = entry.binding;
            entry.direct_guest = b.kind == DMSH_VK_KIND_CBUF && (b.binding == 1 || b.binding == 2);
        }
        if (timing_.trace_hitches)
            std::fprintf(stderr, "[nvn] Direct vertex constants for %.*s\n",
                         static_cast<int>(vertex.name.size()), vertex.name.data());
    }
    append_bindings(bindings.entries, NVN_SHADER_STAGE_FRAGMENT, &fragment, read_only_storage);
    if (predicate_feedback_ && !fragment.feedback_tiles.empty()) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 features{};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &features, sizeof(features))) &&
            features.WaveOps) {
            tile_support_ = true;
            GuestBinding tiles{{}, &fragment, NVN_SHADER_STAGE_FRAGMENT};
            tiles.feedback_tiles = true;
            tiles.binding.set = 2;
            tiles.binding.count = 1;
            bindings.entries.push_back(tiles);
        }
    }
    std::vector<D3D12_DESCRIPTOR_RANGE> ranges;
    auto parameters = binding_parameters(bindings, ranges);
    const auto resource_roots = static_cast<UINT>(parameters.size());
    if (!vertex.point_geometry.empty()) {
        D3D12_ROOT_PARAMETER viewport{};
        viewport.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        viewport.Constants = {0, 1, 2};
        viewport.ShaderVisibility = D3D12_SHADER_VISIBILITY_GEOMETRY;
        parameters.push_back(viewport);
    }
    D3D12_ROOT_PARAMETER vertex_info{};
    vertex_info.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    vertex_info.Constants = {0, 1, 2};
    vertex_info.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    parameters.push_back(vertex_info);
    vertex_info.Constants = {1, 1, 1};
    parameters.push_back(vertex_info);
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.NumParameters = static_cast<UINT>(parameters.size());
    root.pParameters = parameters.data();
    root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    geometry.root = root_signature(device_.Get(), root);
    geometry.resource_roots = resource_roots;
    geometry.bindings = std::move(bindings);
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC Replay::Device::graphics_desc(const GuestPipelineKey &key,
    const GraphicsShader &vertex, const GraphicsShader &fragment, ID3D12RootSignature *root,
    std::array<D3D12_INPUT_ELEMENT_DESC, 32> &input, bool read_only_storage)
{
    const bool point_geometry = key.point_geometry;
    UINT attribute_count = 0;
    uint32_t streams = 0, packed_attributes = 0;
    constexpr UINT zero_input_slot = UINT_MAX;
    for (unsigned i = 0; i < input.size(); ++i) {
        if (!(vertex.inputs & (1u << i))) continue;
        va_st attribute{};
        if (i < key.attributes.size())
            attribute = std::bit_cast<va_st>(key.attributes[i]);
        if (!attribute.fmt) {
            const auto type = (vertex.vertex_types >> (i * 2)) & 3;
            const auto format = type == DMSH_VK_TYPE_UINT ? DXGI_FORMAT_R32G32B32A32_UINT :
                type == DMSH_VK_TYPE_SINT ? DXGI_FORMAT_R32G32B32A32_SINT : DXGI_FORMAT_R32G32B32A32_FLOAT;
            input[attribute_count++] = {"TEXCOORD", i, format, zero_input_slot, 0,
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0};
            continue;
        }
        if (attribute.stream >= 16)
            throw std::runtime_error("Invalid NVN vertex attribute stream");
        const auto divisor = key.divisors[attribute.stream];
        const bool separate = separate_vertex_stream(attribute);
        if (separate) packed_attributes |= 1u << i;
        else streams |= 1u << attribute.stream;
        input[attribute_count++] = {"TEXCOORD", i,
            expand_vertex_float4(attribute.fmt) ? DXGI_FORMAT_R32G32B32A32_FLOAT : vertex_format(attribute.fmt),
            separate ? 16 + i : attribute.stream, separate ? 0u : attribute.offset,
            divisor ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
            divisor};
    }
    const auto zero_stream = std::countr_zero(~(streams | (packed_attributes << 16)));
    for (auto &element : std::span(input).first(attribute_count)) {
        if (element.InputSlot != zero_input_slot) continue;
        element.InputSlot = zero_stream;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = root;
    const auto linked = [&](std::string_view key, std::string_view partner,
                            std::string_view suffix, std::string_view stage) {
        return guest_access_.linked_shader ? guest_access_.linked_shader(key, partner, suffix, stage)
                                           : std::span<const std::byte>{};
    };
    const auto code = point_geometry ? (key.lower_left ? vertex.point_lower_left_code : vertex.point_code)
                                     : draw_vertex_code(vertex, fragment, key.lower_left);
    if (code.empty()) throw std::runtime_error("Rebuild the DXIL library to include the lower-left vertex shader");
    desc.VS = {code.data(), code.size()};
    if (point_geometry) {
        auto geometry = linked(vertex.name, fragment.name, ".point-geometry", "gs");
        if (geometry.empty()) geometry = vertex.point_geometry;
        desc.GS = {geometry.data(), geometry.size()};
    }
    const bool alpha = key.color & graphics_alpha_test;
    auto pixel = read_only_storage ? (alpha ? fragment.read_only_storage_alpha : fragment.read_only_storage) :
        linked(fragment.name, vertex.name, alpha ? ".alpha" : "", "ps");
    if (pixel.empty() && alpha) {
        pixel = linked(fragment.name, {}, ".alpha", "ps");
        if (pixel.empty())
            throw std::runtime_error("DXIL library needs an alpha test variant for " + std::string(fragment.name));
    }
    if (pixel.empty() && tile_support_) pixel = fragment.feedback_tiles;
    if (pixel.empty()) pixel = fragment.code;
    desc.PS = {pixel.data(), pixel.size()};
    desc.InputLayout = {input.data(), attribute_count};
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = (key.polygon & 3) == NVN_FACE_FRONT ? D3D12_CULL_MODE_FRONT :
        (key.polygon & 3) == NVN_FACE_BACK ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
    desc.RasterizerState.FrontCounterClockwise = ((key.polygon >> 2) == NVN_FRONT_FACE_CCW) != key.lower_left;
    desc.RasterizerState.DepthClipEnable = !key.depth_clamp;
    desc.RasterizerState.DepthBias = key.depth_bias;
    desc.RasterizerState.SlopeScaledDepthBias = std::bit_cast<float>(key.slope_bias);
    desc.RasterizerState.DepthBiasClamp = std::bit_cast<float>(key.bias_clamp);
    desc.PrimitiveTopologyType = key.topology;
    desc.IBStripCutValue = key.strip_cut;
    desc.NumRenderTargets = key.target_count;
    std::copy_n(key.target_formats.begin(), key.target_count, desc.RTVFormats);
    desc.SampleDesc.Count = 1;
    desc.DSVFormat = key.depth_format;
    if (key.depth_format != DXGI_FORMAT_UNKNOWN) {
        const auto ds = std::bit_cast<ds_st>(key.depth_stencil);
        auto &native = desc.DepthStencilState;
        native.DepthEnable = ds.dt;
        native.DepthWriteMask = ds.dw ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        native.DepthFunc = ds.dt ? static_cast<D3D12_COMPARISON_FUNC>(ds.df) : D3D12_COMPARISON_FUNC_ALWAYS;
        native.StencilEnable = ds.st;
        if (ds.st) {
            native.StencilReadMask = static_cast<UINT8>(key.stencil_masks[0]);
            native.StencilWriteMask = static_cast<UINT8>(key.stencil_masks[1]);
            native.FrontFace = {static_cast<D3D12_STENCIL_OP>(ds.fail_f),
                static_cast<D3D12_STENCIL_OP>(ds.zfail_f), static_cast<D3D12_STENCIL_OP>(ds.zpass_f),
                static_cast<D3D12_COMPARISON_FUNC>(ds.sf_f)};
            native.BackFace = {static_cast<D3D12_STENCIL_OP>(ds.fail_b),
                static_cast<D3D12_STENCIL_OP>(ds.zfail_b), static_cast<D3D12_STENCIL_OP>(ds.zpass_b),
                static_cast<D3D12_COMPARISON_FUNC>(ds.sf_b)};
        }
    }
    desc.BlendState.IndependentBlendEnable = key.target_count > 1;
    const bool replicated = replicate_blend_alpha(key);
    for (unsigned i = 0; i < key.target_count; ++i) {
        if (key.target_formats[i] == DXGI_FORMAT_UNKNOWN) continue;
        const auto blend_state = std::bit_cast<blend_st>(key.blends[i] << 3);
        auto &blend = desc.BlendState.RenderTarget[i];
        blend.RenderTargetWriteMask = static_cast<UINT8>((key.mask >> (i * 4)) & 15);
        blend.BlendEnable = (key.color >> i) & 1;
        if (!blend.BlendEnable) {
            blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
            blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
            blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            continue;
        }
        blend.SrcBlend = blend_factor(blend_state.src_rgb, false, replicated);
        blend.DestBlend = blend_factor(blend_state.dst_rgb, false, replicated);
        blend.BlendOp = blend_operation(blend_state.eq_rgb);
        blend.SrcBlendAlpha = blend_factor(blend_state.src_a, true);
        blend.DestBlendAlpha = blend_factor(blend_state.dst_a, true);
        blend.BlendOpAlpha = blend_operation(blend_state.eq_a);
    }
    return desc;
}

void Replay::Device::warm_next_recipe(const GraphicsPipelineCache::Recipe *recipe)
{
    if (!guest_access_.history_shader) return;
    if (!recipe) recipe = pipeline_library_->next_recipe();
    if (!recipe) return;
    try {
        const auto *names = recipe->names.data();
        // Compute recipes store one name. Validate the full signature before
        // enqueueing work since the same key can have different bindings.
        if (!names[16]) {
            const auto shader = guest_access_.history_shader({names, 16}, "cs");
            if (shader.code.empty() || GraphicsPipelineCache::compute_name(shader) != recipe->names ||
                (recipe->signature && GraphicsPipelineCache::compute_signature(shader) != recipe->signature)) return;
            pipeline_library_->warm_compute(shader, [&] {
                GuestProgram program{{}, {}, shader, {}, {}, {}};
                prepare_compute(program);
                return program.compute_root;
            }, true);
            if (timing_.trace_hitches)
                std::printf("[timing] Frame %llu preparing history compute %.*s\n",
                            static_cast<unsigned long long>(presented_frames_), 16, names);
            return;
        }
        const auto vertex = guest_access_.history_shader({names, 16}, "vs");
        const auto fragment = guest_access_.history_shader({names + 16, 16}, "ps");
        if (GraphicsPipelineCache::pair_of(vertex, fragment) != recipe->names) return;
        auto candidate = *recipe;
        if (!candidate.signature) {
            auto &key = candidate.key;
            key.divisors = {};
            const auto slots = pixel_targets(fragment.code);
            while (key.target_count && !(slots & (1u << (key.target_count - 1)))) {
                const auto i = --key.target_count;
                key.target_formats[i] = DXGI_FORMAT_UNKNOWN;
                key.blends[i] = 0;
                key.mask &= ~(15u << (4 * i));
                key.color &= ~(1u << i);
            }
            for (unsigned i = 0; i < key.attributes.size(); ++i) {
                if (!(vertex.inputs & (1u << i))) { key.attributes[i] = 0; continue; }
                const auto stream = std::bit_cast<va_st>(key.attributes[i]).stream;
                if (stream >= 16) return;
                key.divisors[stream] = recipe->key.divisors[stream];
            }
        }
        GuestPipeline geometry;
        GuestPipeline read_only_geometry;
        pipeline_library_->schedule(candidate, vertex, fragment,
            [&](GraphicsPipelineCache::Job &job, const GuestPipelineKey &key) {
                prepare_history_graphics(job, geometry, read_only_geometry, vertex, fragment, key);
                if (timing_.trace_hitches)
                    std::printf("[timing] Frame %llu preparing history pipeline %016llx\n",
                                static_cast<unsigned long long>(presented_frames_),
                                static_cast<unsigned long long>(job.signature));
            });
    } catch (const std::exception &) {
        // Missing or stale library data must not prevent live registration.
    }
}

void Replay::Device::prepare_history_graphics(GraphicsPipelineCache::Job &job, GuestPipeline &geometry,
    GuestPipeline &read_only_geometry, const GraphicsShader &vertex, const GraphicsShader &fragment,
    const GuestPipelineKey &key)
{
    if (!geometry.root) graphics_root(geometry, vertex, fragment);
    job.desc = graphics_desc(key, vertex, fragment, geometry.root.Get(), job.inputs);
    const bool alpha = key.color & graphics_alpha_test;
    const auto read_only = alpha ? fragment.read_only_storage_alpha : fragment.read_only_storage;
    if (job.signature && !key.point_geometry && !read_only.empty() &&
        GraphicsPipelineCache::signature(key, job.desc, vertex, fragment) != job.signature) {
        if (!read_only_geometry.root) graphics_root(read_only_geometry, vertex, fragment, true);
        job.desc = graphics_desc(key, vertex, fragment, read_only_geometry.root.Get(), job.inputs, true);
    }
}

void Replay::Device::warm_graphics(uint64_t serial, const GuestProgram &program)
{
    try {
        GuestPipeline read_only_geometry;
        pipeline_library_->warm(program.vertex, program.fragment,
            [&](GraphicsPipelineCache::Job &job, const GuestPipelineKey &key) {
                auto &geometry = guest_pipelines_[{serial, serial, false}];
                prepare_history_graphics(job, geometry, read_only_geometry, program.vertex, program.fragment, key);
            });
    } catch (const std::exception &) {
        // The first draw can still build a pipeline from the live guest state.
    }
}

// An instance may change the affine transform and rebind unused vertex
// inputs. Match the entire nested call before advancing the parent list.
// A barrier, counter, indirect argument or any other state ends the batch.
bool Replay::Device::batch_affine(std::span<const std::byte> payload, std::span<const std::byte> &records,
                                  ReplayState &state, const GuestPipeline::State &pipeline, p_draw_idx &batch)
{
    constexpr size_t matrix = 3 * 16;
    constexpr int capacity = 16;
    auto &block = state.uniform_buffers[NVN_SHADER_STAGE_VERTEX][4];
    batch = read_draw<p_draw_idx>(payload);
    if (batch.instances != 1 || batch.count <= 0 || block.size != 256) return false;

    // The normal constant path can snapshot GPU writes. Only gather
    // transforms whose guest memory is still authoritative.
    const auto readable = [&](uint64_t address) {
        if (!address || address > UINT64_MAX - block.size) return false;
        auto it = shader_storage_.lower_bound(address);
        if (it != shader_storage_.begin()) --it;
        for (; it != shader_storage_.end() && it->first < address + matrix; ++it)
            if (it->second.shader_modified && it->first + it->second.guest.size() > address) return false;
        return true;
    };
    if (!readable(block.address)) return false;

    using Bytes = std::span<const std::byte>;
    const auto take = [](Bytes &list, unsigned op, Bytes &data) {
        if (list.size() < sizeof(op_hdr)) return false;
        const auto h = read_prefix<op_hdr>(list);
        if (h.op != op || h.size < sizeof(h) || h.size > list.size() || h.size % 8) return false;
        data = list.subspan(sizeof(h), h.size - sizeof(h));
        list = list.subspan(h.size);
        return true;
    };
    const auto call = [&](Bytes &list, Bytes &body) {
        Bytes handle;
        if (!take(list, OP_CALL, handle) || handle.size() != sizeof(uint64_t)) return false;
        body = guest_access_.recording(read_payload<uint64_t>(handle));
        return !body.empty();
    };
    const auto ended = [&](Bytes list) {
        Bytes data;
        return take(list, OP_END, data) && data.empty() && list.empty();
    };
    std::array<std::byte, matrix * capacity> bank;
    const auto first = block.address;
    while (batch.instances < capacity) {
        Bytes next = records, outer, inner, draw, uniform, attr, stream, a, b;
        if (!call(next, outer) || !take(next, OP_DRAW_IDX, draw) || draw.size() != payload.size() ||
            std::memcmp(draw.data(), payload.data(), draw.size()) ||
            !call(outer, inner) || !take(outer, OP_BIND_UBO_SMALL, uniform) || !ended(outer) ||
            !take(inner, OP_BIND_VATTR, attr) || !take(inner, OP_BIND_VSTREAM, stream) ||
            !take(inner, OP_BIND_VBUF1, a) || !take(inner, OP_BIND_VBUF1, b) || !ended(inner)) break;

        const auto u = read_payload<p_bind_ubo_small>(uniform);
        if (u.stage != NVN_SHADER_STAGE_VERTEX || u.index != 4 || u.size != block.size || !readable(u.addr)) break;
        const auto attributes = read_vertex_state<p_bind_vattr>(attr);
        const auto streams = read_vertex_state<p_bind_vstream>(stream);
        if (!attributes.n || attributes.st[0] != state.attributes.st[0] || !streams.n ||
            streams.st[0].stride != state.streams.st[0].stride || streams.st[0].divisor) break;
        const auto v0 = read_payload<p_bind_vbuf1>(a), v1 = read_payload<p_bind_vbuf1>(b);
        const auto matches = [&](const auto &v) {
            return v.index < state.vertex_buffers.size() && (v.index ||
                (v.addr == state.vertex_buffers[0].address && v.size == state.vertex_buffers[0].size));
        };
        if (!matches(v0) || !matches(v1)) break;
        std::memcpy(bank.data() + matrix * batch.instances, guest_bytes(u.addr, u.size).data(), matrix);
        state.attributes = attributes;
        state.streams = streams;
        state.vertex_buffers[v0.index] = {v0.addr, v0.size};
        state.vertex_buffers[v1.index] = {v1.addr, v1.size};
        block.address = u.addr;
        records = next;
        ++batch.instances;
    }
    if (batch.instances == 1) return false;
    std::memcpy(bank.data(), guest_bytes(first, block.size).data(), matrix);
    batch.base_instance = 0;
    list_.call<&GraphicsList::SetPipelineState>(pipeline.affine.Get());
    list_.call<&GraphicsList::SetGraphicsRootConstantBufferView>(pipeline.matrix_root,
        upload_bytes(std::span(bank).first(matrix * batch.instances), true));
    prefix_draws_ += batch.instances - 1;
    timing_.draws += batch.instances - 1;
    if (timing_.trace_hitches && presented_frames_ % 120 == 0)
        std::printf("[timing] Frame %llu grouped %d affine instances\n",
                    static_cast<unsigned long long>(presented_frames_ + 1), batch.instances);
    return true;
}

void Replay::Device::draw_guest(std::span<const std::byte> payload, bool indexed,
                               ColorTarget &target, unsigned level, ReplayState &state, PipelineScan *scan,
                               std::span<const std::byte> &records, DepthQueryDraw &repeat, unsigned nesting)
{
    const bool scanning = scan && scan->active;
    const auto setup_started = scanning ? 0 : timing_.now();
    if (!scanning) ++timing_.draws;
    const auto vertex_serial = state.vertex_serial;
    auto *preview = scanning ? scan->targets.get() : nullptr;
    int primitive, base_vertex, base_instance;
    if (indexed) {
        const auto draw = read_draw<p_draw_idx>(payload);
        primitive = draw.prim;
        base_vertex = draw.base_vertex;
        base_instance = draw.base_instance;
    } else {
        const auto draw = read_draw<p_draw>(payload);
        primitive = draw.prim;
        base_vertex = draw.first;
        base_instance = draw.base_instance;
    }
    const auto topology = primitive_topology(primitive);
    // NVN front-and-back culling removes polygons, not points or lines.
    // D3D12 has no equivalent cull mode. Use the vertex-only path for
    // observable vertex writes and produce no fragment or query samples.
    const bool culled = state.polygon.cull == NVN_FACE_FRONT_AND_BACK &&
                        topology.type == D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    const bool rasterize = !state.discard && !culled;
    const auto fragment_serial = rasterize ? state.fragment_serial : 0;
    const auto vs = guest_programs_.find(vertex_serial);
    const auto ps = guest_programs_.find(fragment_serial);
    if (vs == guest_programs_.end() || vs->second.vertex.code.empty() ||
        (rasterize && state.fragment && ps == guest_programs_.end()))
        throw std::runtime_error("NVN draw needs translated graphics stages");
    const auto &vertex = vs->second.vertex;
    const bool physical_stores = has_physical_stores(vertex);
    if (!rasterize && !physical_stores &&
        std::ranges::none_of(vertex.bindings, [](const auto &binding) {
            return binding.kind == DMSH_VK_KIND_IMG ||
                   (binding.kind == DMSH_VK_KIND_SBUF && (binding.flags & DMSH_VK_BF_RW));
        })) return;
    if (physical_stores && std::ranges::any_of(vertex.bindings, [](const auto &binding) {
            return binding.kind == DMSH_VK_KIND_SBUF && (binding.flags & DMSH_VK_BF_RW);
        }))
        throw std::runtime_error("Unsupported mixed NVN physical and storage-buffer writes");
    const GraphicsShader no_fragment{};
    const auto &fragment = ps == guest_programs_.end() ? no_fragment : ps->second.fragment;
    const bool trace_inputs = !scanning && tracing_frame() && target.width(level) >= 768;
    const bool points = primitive == NVN_DRAW_PRIMITIVE_POINTS;
    // Native points already cover one pixel. Expanding them would insert
    // PointCoord ahead of ordinary varyings in the geometry output signature.
    const bool point_geometry = points && rasterize && !vertex.point_geometry.empty() &&
                                (!vertex.unit_point_size || fragment.point_coord);
    const bool alpha_test = rasterize && fragment.alpha_test && state.color.alpha_func &&
        state.color.alpha_func != NVN_ALPHA_FUNC_ALWAYS;
    const auto read_only_code = alpha_test ? fragment.read_only_storage_alpha : fragment.read_only_storage;
    const bool read_only_storage = !scanning && !physical_stores && !point_geometry && !read_only_code.empty() &&
        !(guest_access_.linked_shader &&
          !guest_access_.linked_shader(fragment.name, vertex.name, alpha_test ? ".alpha" : "", "ps").empty()) &&
        can_use_read_only_storage(vertex, fragment, state);
    if (read_only_storage && timing_.profile_gpu) ++timing_.read_only_storage_draws;
    auto &geometry = guest_pipelines_[{vertex_serial, fragment_serial, read_only_storage}];
    if (fragment.point_coord && !point_geometry)
        throw std::runtime_error("NVN point draw needs a matching point-sprite shader pipeline");
    if (state.samples.samples > 1 || state.samples.a2c || state.polygon.mode != NVN_POLYGON_MODE_FILL ||
        state.color.logic_op != NVN_LOGIC_OP_COPY)
        throw std::runtime_error("Unsupported NVN guest graphics pipeline state: inputs " +
            std::to_string(vertex.inputs) + " stencil " + std::to_string(state.depth_stencil.st) +
            " depth " + std::to_string(state.depth_stencil.dt) + " samples " + std::to_string(state.samples.samples) +
            " alpha-to-coverage " + std::to_string(state.samples.a2c) + " polygon " + std::to_string(state.polygon.mode) +
            " cull " + std::to_string(state.polygon.cull) + " offset " + std::to_string(state.polygon.offset_en) +
            " logic " + std::to_string(state.color.logic_op) + " alpha test " + std::to_string(state.color.alpha_func));
    if (trace_inputs) {
        const auto &blend = state.blend[0];
        std::fprintf(stderr, "[nvn] Draw state cull %u face %u depth clamp %d blend %#x %u/%u/%u/%u scissor %d,%d %dx%d\n",
                     state.polygon.cull, state.polygon.front, state.depth_clamp, state.color.blend_en,
                     blend.src_rgb, blend.dst_rgb, blend.src_a, blend.dst_a, state.region.scissor.x,
                     state.region.scissor.y, state.region.scissor.w, state.region.scissor.h);
        if (indexed) {
            const auto draw = read_draw<p_draw_idx>(payload);
            std::fprintf(stderr, "[nvn]     Index type %d count %d base %d: ", draw.itype, draw.count, draw.base_vertex);
            if (draw.count > 0 && draw.itype >= 0 && draw.itype <= 2)
                trace_bytes(guest_bytes(draw.ibuf, uint64_t(draw.count) << draw.itype));
            else std::fputc('\n', stderr);
        }
    }
    if (!scanning && tracing_frame())
        std::fprintf(stderr, "[nvn] Draw %.*s/%.*s RT #%llu depth #%llu channel mask %#x viewport %.0f,%.0f %.0fx%.0f\n",
                     int(vertex.name.size()), vertex.name.empty() ? "" : vertex.name.data(),
                     int(fragment.name.size()), fragment.name.empty() ? "" : fragment.name.data(),
                     static_cast<unsigned long long>(state.colors[0].serial),
                     static_cast<unsigned long long>(state.depth.serial), state.channels.mask,
                     state.region.viewport.v[0][0], state.region.viewport.v[0][1], state.region.viewport.v[0][2],
                     state.region.viewport.v[0][3]);

    auto &bindings = geometry.bindings;
    if (!geometry.root) graphics_root(geometry, vertex, fragment, read_only_storage);

    // Key only the state used by the native pipeline. Guest state objects may
    // carry padding or settings for inactive attachments and vertex streams.
    GuestPipelineKey key{};
    if (alpha_test) key.color |= graphics_alpha_test;
    const unsigned cull = state.polygon.cull == NVN_FACE_FRONT_AND_BACK ? 0u : state.polygon.cull;
    key.polygon = cull | (state.polygon.front << 2);
    key.depth_clamp = state.depth_clamp;
    key.lower_left = state.region.lower_left;
    key.topology = topology.type;
    key.point_geometry = point_geometry;
    bool byte_restart = false;
    if (indexed && topology.strip && state.restart.on) {
        const auto index_type = read_draw<p_draw_idx>(payload).itype;
        const bool wide = index_type == NVN_INDEX_TYPE_UNSIGNED_INT;
        byte_restart = index_type == NVN_INDEX_TYPE_UNSIGNED_BYTE;
        const uint32_t cut = wide ? UINT32_MAX : byte_restart ? UINT8_MAX : UINT16_MAX;
        if (state.restart.index != cut)
            throw std::runtime_error("Unsupported custom NVN strip restart index " + std::to_string(state.restart.index));
        key.strip_cut = wide ? D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFFFFFF : D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF;
    }
    const auto bias_mask = points ? NVN_POLYGON_OFFSET_ENABLE_POINT : NVN_POLYGON_OFFSET_ENABLE_FILL;
    if (state.polygon.offset_en & bias_mask) {
        const auto units = std::round(double(state.offset.units));
        if (!(units >= INT_MIN && units <= INT_MAX) || !std::isfinite(state.offset.factor) ||
            !std::isfinite(state.offset.clamp))
            throw std::runtime_error("Invalid NVN polygon offset");
        key.depth_bias = static_cast<int>(units);
        key.slope_bias = std::bit_cast<uint32_t>(state.offset.factor);
        key.bias_clamp = std::bit_cast<uint32_t>(state.offset.clamp);
    }
    key.target_count = rasterize ? state.target_count : 0;
    const auto color_slots = ps == guest_programs_.end() ? 0xffu : ps->second.color_slots;
    while (key.target_count && !(color_slots & (1u << (key.target_count - 1)))) --key.target_count;
    auto *depth = rasterize && state.depth.serial
        ? (preview ? &preview->depth : &depth_target(state.depth.serial)) : nullptr;
    DepthTarget *read_only_depth = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    UINT stencil_ref = 0;
    if (depth) {
        if (depth->width(state.depth.level) != target.width(level) ||
            depth->height(state.depth.level) != target.height(level))
            throw std::runtime_error("NVN depth and color targets have different render extents");
        key.depth_format = depth->layout.target;
        const auto &ds = state.depth_stencil;
        key.depth_stencil = ds.dt | (ds.dw << 1) | (ds.dt ? ds.df << 2 : 0);
        if (ds.st) {
            const auto stencil_face = state.polygon.cull == NVN_FACE_FRONT ? 1u : 0u;
            if (!depth->layout.stencil)
                throw std::runtime_error("NVN stencil test on a depth-only target");
            key.stencil_masks = {state.stencil[stencil_face][0], state.stencil[stencil_face][1]};
            stencil_ref = state.stencil[stencil_face][2] & 0xff;
            if (state.polygon.cull == NVN_FACE_NONE && state.stencil[0] != state.stencil[1]) {
                if (state.stencil[1][0] != key.stencil_masks[0] ||
                    state.stencil[1][1] != key.stencil_masks[1])
                    throw std::runtime_error("Unsupported NVN independent stencil read or write masks");
                const auto reference_bits = [&](unsigned compare, unsigned fail, unsigned zfail, unsigned pass) {
                    const bool tests_ref = compare != NVN_STENCIL_FUNC_ALWAYS && compare != NVN_STENCIL_FUNC_NEVER;
                    const bool writes_ref = (compare != NVN_STENCIL_FUNC_ALWAYS && fail == NVN_STENCIL_OP_REPLACE) ||
                        (compare != NVN_STENCIL_FUNC_NEVER &&
                            ((ds.dt && ds.df != NVN_DEPTH_FUNC_ALWAYS && zfail == NVN_STENCIL_OP_REPLACE) ||
                             ((!ds.dt || ds.df != NVN_DEPTH_FUNC_NEVER) && pass == NVN_STENCIL_OP_REPLACE)));
                    return (tests_ref ? key.stencil_masks[0] : 0) | (writes_ref ? key.stencil_masks[1] : 0);
                };
                // The shared D3D12 reference needs to agree only on bits used by each face.
                const auto front_bits = reference_bits(ds.sf_f, ds.fail_f, ds.zfail_f, ds.zpass_f);
                const auto back_bits = reference_bits(ds.sf_b, ds.fail_b, ds.zfail_b, ds.zpass_b);
                const UINT back_ref = state.stencil[1][2] & 0xff;
                if ((stencil_ref ^ back_ref) & front_bits & back_bits)
                    throw std::runtime_error("Unsupported NVN conflicting front and back stencil references");
                stencil_ref = (stencil_ref & front_bits) | (back_ref & back_bits);
            }
            key.depth_stencil |= uint64_t{1} << 6 |
                uint64_t(ds.sf_f) << 7 | uint64_t(ds.sf_b) << 11 |
                uint64_t(ds.fail_f) << 15 | uint64_t(ds.zfail_f) << 19 | uint64_t(ds.zpass_f) << 23 |
                uint64_t(ds.fail_b) << 27 | uint64_t(ds.zfail_b) << 31 | uint64_t(ds.zpass_b) << 35;
        }
        if (!scanning) {
            // An unchanged depth/stencil attachment can be tested and sampled in the same draw.
            if (!ds.dw && (!ds.st || !(key.stencil_masks[1] & 0xff))) read_only_depth = depth;
            dsv = read_only_depth ? depth->read_only_view(state.depth.slice, state.depth.level)
                                  : depth->view(state.depth.slice, false, state.depth.level);
        }
    }
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 8> rtvs{};
    std::array<ColorTarget *, 8> color_targets{};
    for (unsigned i = 0; i < key.target_count; ++i) {
        const auto &attachment = state.colors[i];
        if (!attachment.serial || !(color_slots & (1u << i))) {
            rtvs[i] = null_target_heap_->GetCPUDescriptorHandleForHeapStart();
            continue;
        }
        auto &color = preview ? preview->colors[i] : targets_.at(attachment.serial);
        if (!scanning && tracing_frame() && key.target_count > 1)
            std::fprintf(stderr, "[nvn] MRT %u #%llu mask %#x\n", i,
                         static_cast<unsigned long long>(attachment.serial), (state.channels.mask >> (4*i)) & 15);
        color_targets[i] = &color;
        if (color.width(attachment.level) != target.width(level) || color.height(attachment.level) != target.height(level))
            throw std::runtime_error("NVN color targets have different render extents");
        key.target_formats[i] = attachment.srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : color.format;
        if (!scanning) rtvs[i] = color.view(attachment.slice, attachment.srgb, attachment.level);
        key.mask |= state.channels.mask & (15u << (i * 4));
        if ((state.color.blend_en >> i) & 1) {
            const auto &blend = state.blend[i];
            if (blend.adv) throw std::runtime_error("Unsupported NVN advanced blend");
            key.color |= 1u << i;
            key.blends[i] = uint64_t(blend.src_rgb) | uint64_t(blend.dst_rgb) << 7 |
                uint64_t(blend.src_a) << 14 | uint64_t(blend.dst_a) << 21 |
                uint64_t(blend.eq_rgb) << 28 | uint64_t(blend.eq_a) << 31;
        }
    }
    // A visibility test needs the depth buffer and the original shaders, but
    // binding a fully masked RTV can still cost a full color pass on tile GPUs.
    // Validate the attachments above before dropping color state from the PSO.
    if (depth && key.target_count && !key.mask && state.depth_stencil.dt &&
        !state.depth_stencil.dw && !state.depth_stencil.st && !alpha_test &&
        std::ranges::all_of(bindings.entries, [](const auto &b) { return binding_type(b) == BindingType::cbv; })) {
        key.target_count = 0;
        key.target_formats = {};
        key.color = 0;
        key.blends = {};
    }
    uint32_t streams = 0, packed_attributes = 0;
    bool zero_vertices = false;
    for (unsigned i = 0; i < 32; ++i) {
        if (!(vertex.inputs & (1u << i))) continue;
        va_st attribute{};
        if (i < std::size(state.attributes.st) && i < static_cast<unsigned>(state.attributes.n))
            attribute = std::bit_cast<va_st>(state.attributes.st[i]);
        if (!attribute.fmt) {
            zero_vertices = true;
            continue;
        }
        if (attribute.stream >= 16) throw std::runtime_error("Invalid NVN vertex attribute stream");
        const auto &stream = state.streams.st[attribute.stream];
        key.attributes[i] = state.attributes.st[i];
        key.divisors[attribute.stream] = stream.stride ? stream.divisor : 0;
        if (separate_vertex_stream(attribute)) packed_attributes |= 1u << i;
        else streams |= 1u << attribute.stream;
    }
    const auto zero_stream = std::countr_zero(~(streams | (packed_attributes << 16)));
    auto pipeline = geometry.pipelines.find(key);
    if (scanning && pipeline != geometry.pipelines.end()) return;
    if (pipeline == geometry.pipelines.end()) {
        std::array<D3D12_INPUT_ELEMENT_DESC, 32> input{};
        const auto desc = graphics_desc(key, vertex, fragment, geometry.root.Get(), input, read_only_storage);
        ComPtr<ID3D12PipelineState> native;
        const auto started = timing_.now();
        const auto prior_status = device_->GetDeviceRemovedReason();
        const auto signature = pipeline_library_ ? GraphicsPipelineCache::signature(key, desc, vertex, fragment) : 0;
        if (scanning) {
            if (signature != scan->skip && pipeline_library_->can_scan(signature)) {
                const auto names = GraphicsPipelineCache::pair_of(vertex, fragment);
                pipeline_library_->schedule({names, signature, key}, vertex, fragment,
                    [&](GraphicsPipelineCache::Job &job, const GuestPipelineKey &) {
                        job.inputs = input;
                        job.desc = desc;
                        job.desc.InputLayout.pInputElementDescs = job.inputs.data();
                    });
                if (++scan->queued == 2) pipeline_library_->parallelize_scan();
            }
            return;
        }
        const auto lookup_started = timing_.trace_hitches && pipeline_library_ ? timing_.now() : 0;
        const bool in_library = pipeline_library_ &&
            pipeline_library_->load(signature, key, GraphicsPipelineCache::pair_of(vertex, fragment), desc, native);
        if (lookup_started) {
            const auto lookup_ticks = timing_.now() - lookup_started;
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            const double ms = 1000.0 / frequency.QuadPart;
            if (!in_library || (lookup_started - started + lookup_ticks) * ms >= 1.0)
                std::printf("[timing] Frame %llu pipeline %016llx %s, prepare %.2f ms, lookup %.2f ms, %.*s/%.*s%s\n",
                            static_cast<unsigned long long>(presented_frames_ + 1),
                            static_cast<unsigned long long>(signature), in_library ? "hit" : "miss",
                            (lookup_started - started) * ms, lookup_ticks * ms,
                            int(vertex.name.size()), vertex.name.empty() ? "" : vertex.name.data(),
                            int(fragment.name.size()), fragment.name.empty() ? "" : fragment.name.data(),
                            read_only_storage ? " (read-only storage)" : "");
        }
        if (!in_library && scan && !scan->attempted) {
            // Reconstruct the submission from the queue's last committed
            // state. Only the live path can publish draws or record recipes.
            scan->attempted = scan->active = true;
            scan->skip = signature;
            try {
                ReplayState preview = scan->queue ? queues_.at(scan->queue) : ReplayState{};
                preview.region.lower_left = state.region.lower_left;
                preview.near_minus_w = state.near_minus_w;
                for (auto commands : scan->lists) replay(commands, preview, scan);
            } catch (const std::exception &) {
                // Only live replay reports errors and publishes state.
            }
            scan->targets.reset();
            scan->active = false;
            if (timing_.trace_hitches)
                std::printf("[timing] Frame %llu queued %u upcoming pipelines\n",
                            static_cast<unsigned long long>(presented_frames_ + 1), scan->queued);
        }
        const auto status = in_library ? S_OK : create_notified_pipeline(guest_access_.pipeline_creation, [&] {
            return device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&native));
        });
        if (!in_library && SUCCEEDED(status) && pipeline_library_) pipeline_library_->store(signature, native.Get());
        const auto elapsed = timing_.now() - started;
        if (in_library) {
            ++timing_.pipeline_cache_hits;
            timing_.pipeline_load_cost += elapsed;
        } else {
            ++timing_.pipeline_builds;
            timing_.pipeline_cost += elapsed;
        }
        if (FAILED(status)) {
            std::fprintf(stderr, "[nvn] Rejected D3D12 pipeline: vertex %.*s pixel %.*s attachment %u blend mask %u\n",
                         int(vertex.name.size()), vertex.name.empty() ? "" : vertex.name.data(),
                         int(fragment.name.size()), fragment.name.empty() ? "" : fragment.name.data(),
                         unsigned(key.target_formats[0]), unsigned(state.color.blend_en));
            std::fprintf(stderr, "[nvn] PSO prior device status %#x primitive %d targets %u depth %u and %u inputs\n",
                         unsigned(prior_status), primitive, key.target_count, unsigned(key.depth_format), desc.InputLayout.NumElements);
            print_pipeline_messages(device_.Get());
            print_device_removal(device_.Get(), list_.Get(), draw_breadcrumbs_);
            check(status, "Create guest NVN DXIL pipeline");
        }
        if (pipeline_library_ && (read_only_storage || vertex_serial == fragment_serial))
            pipeline_library_->remember(signature, key, GraphicsPipelineCache::pair_of(vertex, fragment));
        GuestPipeline::State compiled{std::move(native), {}, {}};
        if (guest_access_.linked_shader && !fragment.feedback_tiles.empty() &&
            desc.PS.pShaderBytecode == fragment.feedback_tiles.data()) {
            const auto code = guest_access_.linked_shader(fragment.name, {}, ".unmarked", "ps");
            if (!code.empty()) {
                auto variant = desc;
                variant.PS = {code.data(), code.size()};
                create_notified_pipeline(guest_access_.pipeline_creation, [&] {
                    return device_->CreateGraphicsPipelineState(&variant, IID_PPV_ARGS(&compiled.unmarked));
                });
            }
        }
        // Only a certified pair has an affine variant. It reads position
        // from attribute zero and three rows from vertex uniform slot four.
        if (affine_instances_ && guest_access_.linked_shader && !key.target_count && !desc.GS.BytecodeLength &&
            !alpha_test && !physical_stores && vertex.inputs == 1 && streams == 1 &&
            !packed_attributes && !key.divisors[0] && desc.PS.pShaderBytecode == fragment.code.data() &&
            desc.VS.pShaderBytecode == (key.lower_left ? vertex.lower_left_code : vertex.code).data() &&
            std::ranges::all_of(bindings.entries, [](const auto &entry) {
                return entry.direct_guest || entry.binding.kind == DMSH_VK_KIND_SUPPORT;
            })) {
            const auto matrix = std::ranges::find_if(bindings.entries, [](const auto &entry) {
                return entry.direct_guest && entry.stage == NVN_SHADER_STAGE_VERTEX &&
                       entry.binding.binding == 1 && entry.binding.reg == 4;
            });
            if (matrix != bindings.entries.end()) {
                const auto code = guest_access_.linked_shader(vertex.name, fragment.name,
                    key.lower_left ? ".lower-left.affine" : ".affine", "vs");
                if (!code.empty()) {
                    auto variant = desc;
                    variant.VS = {code.data(), code.size()};
                    compiled.matrix_root = matrix->root;
                    create_notified_pipeline(guest_access_.pipeline_creation, [&] {
                        return device_->CreateGraphicsPipelineState(&variant, IID_PPV_ARGS(&compiled.affine));
                    });
                }
            }
        }
        // Only the input assembler may observe the changing instance number.
        // Check the linked shaders, and exclude driver constants and UAVs.
        const auto ordinary_inputs = [](const D3D12_SHADER_BYTECODE &shader, bool vertex_stage) {
            return simple_inputs({static_cast<const std::byte *>(shader.pShaderBytecode), shader.BytecodeLength},
                                 vertex_stage, true);
        };
        compiled.consecutive_instances = !desc.GS.BytecodeLength && !packed_attributes &&
            std::ranges::find(key.divisors, 1) != std::end(key.divisors) &&
            std::ranges::all_of(key.divisors, [](auto d) { return d <= 1; }) &&
            std::ranges::all_of(bindings.entries, [](const auto &entry) {
                const auto kind = entry.binding.kind;
                return kind == DMSH_VK_KIND_SUPPORT || kind == DMSH_VK_KIND_CBUF || kind == DMSH_VK_KIND_C1 ||
                       kind == DMSH_VK_KIND_TEX || kind == DMSH_VK_KIND_SAMP || kind == DMSH_VK_KIND_SAMP_TEX;
            }) && ordinary_inputs(desc.VS, true) && ordinary_inputs(desc.PS, false);
        // Only the base pixel program has a size-specialized counterpart.
        // Keep the normal pipeline if the optional PSO cannot be created.
        if (!fragment.gather_code.empty() && !fragment.gather_extents.empty() &&
            desc.PS.pShaderBytecode == fragment.code.data()) {
            auto alternate = desc;
            alternate.PS = {fragment.gather_code.data(), fragment.gather_code.size()};
            create_notified_pipeline(guest_access_.pipeline_creation, [&] {
                return device_->CreateGraphicsPipelineState(&alternate, IID_PPV_ARGS(&compiled.gather));
            });
        }
        // A profile may certify early depth, no vertex side effects and no
        // pixel depth export for the base binaries only. Keep the original
        // rasterization and depth comparison, with all writes disabled.
        if (predicate_feedback_ && visibility_pair_.size() == 33 &&
            std::string_view(visibility_pair_).substr(0, 16) == vertex.name &&
            std::string_view(visibility_pair_).substr(17) == fragment.name &&
            desc.VS.pShaderBytecode == vertex.code.data() && desc.PS.pShaderBytecode == fragment.code.data() &&
            !compiled.gather && !point_geometry && !physical_stores && !alpha_test &&
            desc.DepthStencilState.DepthEnable && !desc.DepthStencilState.StencilEnable) {
            auto probe = desc;
            probe.PS = {};
            for (auto &output : probe.BlendState.RenderTarget) output.RenderTargetWriteMask = 0;
            probe.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            create_notified_pipeline(guest_access_.pipeline_creation, [&] {
                return device_->CreateGraphicsPipelineState(&probe, IID_PPV_ARGS(&compiled.visibility));
            });
        }
        pipeline = geometry.pipelines.emplace(key, std::move(compiled)).first;
    }
    prepare_storage_ranges(bindings.entries, state);
    list_.call<&GraphicsList::SetGraphicsRootSignature>(geometry.root.Get());
    const int vertex_info[]{base_vertex, base_instance};
    const auto vertex_info_at = geometry.resource_roots + !vertex.point_geometry.empty();
    list_.record([vertex_info_at, vertex_info](auto *list) {
        list->SetGraphicsRoot32BitConstants(vertex_info_at, 2, vertex_info, 0);
    });
    list_.call<&GraphicsList::SetGraphicsRoot32BitConstant>(vertex_info_at + 1, state.near_minus_w, 0);
    if (point_geometry) {
        const float width = state.region.viewport.n ? state.region.viewport.v[0][2] : float(target.width(level));
        const float height = state.region.viewport.n ? state.region.viewport.v[0][3] : float(target.height(level));
        if (width <= 0 || height <= 0) return;
        const float clip_per_pixel[]{2.f / width, 2.f / height};
        list_->SetGraphicsRoot32BitConstants(geometry.resource_roots, 2, clip_per_pixel, 0);
    }
    const auto vertex_started = timing_.now();
    timing_.draw_setup_cost += vertex_started - setup_started;
    std::array<D3D12_VERTEX_BUFFER_VIEW, D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT> vertices{};
    uint32_t occupied = streams | (packed_attributes << 16);
    if (zero_vertices) {
        constexpr uint32_t zeros[4]{};
        if (!zero_vertex_input_) zero_vertex_input_ = upload_bytes(std::as_bytes(std::span(zeros)), false);
        vertices[zero_stream] = {zero_vertex_input_, sizeof(zeros), 0};
        occupied |= 1u << zero_stream;
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (!(streams & (1u << i))) continue;
        const auto &range = state.vertex_buffers[i];
        const auto stride = state.streams.st[i].stride;
        if (stride > D3D12_REQ_MULTI_ELEMENT_STRUCTURE_SIZE_IN_BYTES)
            throw std::runtime_error("Invalid NVN vertex stream stride");
        if (trace_inputs) {
            const auto attribute = std::bit_cast<va_st>(state.attributes.st[0]);
            std::fprintf(stderr, "[nvn]     Vertex stream %u stride %u attrib 0 format %u offset %u: ",
                         i, stride, attribute.fmt, attribute.offset);
            trace_bytes(guest_bytes(range.address, range.size));
        }
        vertices[i] = {input_buffer(range.address, range.size), static_cast<UINT>(range.size), stride};
    }
    const auto packed_started = timing_.now();
    for (unsigned i = 0; i < 16; ++i) {
        if (!(packed_attributes & (1u << i))) continue;
        const auto attribute = std::bit_cast<va_st>(key.attributes[i]);
        const auto &range = state.vertex_buffers[attribute.stream];
        const auto stride = state.streams.st[attribute.stream].stride;
        const auto upload_key = std::tuple{range.address, range.size, uint32_t(stride), key.attributes[i]};
        if (const auto *cached = packed_vertex_uploads_.lookup(upload_key)) {
            vertices[16 + i] = *cached;
            continue;
        }
        const auto view = expand_vertex_float4(attribute.fmt)
            ? decode_packed_vertices(range, stride, attribute)
            : align_vertices(range, stride, attribute);
        packed_vertex_uploads_.emplace(upload_key, view);
        vertices[16 + i] = view;
    }
    const auto bindings_started = timing_.now();
    uint64_t compact = 0;
    unsigned projection_slot = UINT_MAX;
    const bool project = project_positions_ && vertex.projection_row && depth && !key.target_count &&
                         !key.lower_left && !point_geometry && !alpha_test && !read_only_storage;
    if ((compact_positions_ || project) && indexed && !key.mask && state.depth_stencil.dw && vertex.inputs == 1 &&
        occupied == streams && std::has_single_bit(streams)) {
        const auto cmd = read_draw<p_draw_idx>(payload);
        const unsigned slot = std::countr_zero(streams);
        const auto attr = std::bit_cast<va_st>(key.attributes[0]);
        const bool wide = cmd.itype == NVN_INDEX_TYPE_UNSIGNED_INT && cmd.count >= 65536;
        // Preserve the 64 KiB mesh minimum independently of raw upload reuse.
        const bool short_list = project && cmd.itype == NVN_INDEX_TYPE_UNSIGNED_SHORT && cmd.count >= 32768;
        if (cmd.prim == NVN_DRAW_PRIMITIVE_TRIANGLES && (wide || short_list) &&
            cmd.count <= 262144 && !cmd.base_vertex && !key.strip_cut &&
            vertices[slot].StrideInBytes == sizeof(PositionBits) && !attr.offset && !key.divisors[slot] &&
            attr.fmt == NVN_FORMAT_RGB32F && cmd.instances <= 1 &&
            std::ranges::all_of(bindings.entries, [](const auto &b) {
                return b.stage != NVN_SHADER_STAGE_VERTEX || binding_type(b) == BindingType::cbv;
            })) {
            const auto code = draw_vertex_code(vertex, fragment, key.lower_left);
            if (project && code.data() == vertex.code.data() && simple_inputs(code, true) &&
                simple_inputs(fragment.code, false) &&
                (!guest_access_.linked_shader || guest_access_.linked_shader(fragment.name, vertex.name, "", "ps").empty()) &&
                std::ranges::all_of(bindings.entries, [](const auto &b) { return binding_type(b) == BindingType::cbv; }))
                projection_slot = slot;
            else if (wide && compact_positions_ && simple_inputs(code, true))
                compact = compact_positions(cmd, state.vertex_buffers[slot], vertices[slot]);
        }
    }
    if (occupied) list_.vertices(std::bit_width(occupied), vertices.data());
    const auto vertex_finished = timing_.now();
    timing_.vertex_cost += vertex_finished - vertex_started;
    timing_.packed_vertex_cost += bindings_started - packed_started;
    timing_.vertex_bind_cost += vertex_finished - bindings_started;

    GatherMatch gather{fragment.gather_extents};
    const auto &compiled = pipeline->second;
    const auto writer = compiled.unmarked && indexed && tile_writers_.size() < max_tile_writers
        ? read_draw<p_draw_idx>(payload) : p_draw_idx{};
    const bool track_writer = writer.count > 0;
    const bool unmarked = track_writer && std::ranges::any_of(previous_tile_writers_, [&](const auto &old) {
        return old.indices == writer.ibuf && old.count == writer.count &&
               (old.hidden || (!old.consumed && old.count >= min_tile_writer_indices));
    });
    if (unmarked) list_.call<&GraphicsList::SetPipelineState>(compiled.unmarked.Get());
    else if (!compiled.gather) list_.call<&GraphicsList::SetPipelineState>(compiled.normal.Get());
    if (physical_stores) begin_physical_stores();
    const bool writes_tiles = !unmarked && tile_support_ && !fragment.feedback_tiles.empty() && !alpha_test &&
        !read_only_storage && (!guest_access_.linked_shader ||
            guest_access_.linked_shader(fragment.name, vertex.name, "", "ps").empty());
    ColorTarget *overwrite = nullptr;
    const auto matches_triangle = [&](std::string_view pair) {
        return pair.size() == 33 && pair.substr(0, 16) == vertex.name && pair.substr(17) == fragment.name;
    };
    const bool doubles_z = matches_triangle(feedback_triangle_xyz_);
    if (indexed && exchanged_ < feedback_spares_.size() &&
        (doubles_z ? !exchanged_ : matches_triangle(feedback_triangle_) && (!exchanged_ || exchanged_xyz_)) &&
        key.target_count == 1 && color_targets[0] == &target && !alpha_test && !predicated_ &&
        target.format == DXGI_FORMAT_R11G11B10_FLOAT && !target.volume && !target.block_target &&
        target.slices == 1 && target.mips == 1 && target.width(0) == 1920 && target.height(0) == 1080 &&
        covers_feedback_target(read_draw<p_draw_idx>(payload), key, state, vertices[0], doubles_z))
        overwrite = &target;
    const bool observe = compiled.visibility && depth && indexed && counting_ && !predicated_ &&
                         prior_feedback_.empty() && key.target_count > 1 && !overwrite && !writes_tiles;
    // History only controls whether the extra query is worth issuing.
    // The GPU always tests the current geometry before omitting a copy.
    delay_feedback_ = observe && hidden_draws_ >= 2;
    if (scene_pairs_.size() >= 67 && !temporal_failed_) {
        if (scene_.frame != presented_frames_) {
#ifdef NVN_D3D12_FSR3
            scene_.cameras.clear();
            scene_.shifted.clear();
            if (scene_.width && scene_.last + 1 == presented_frames_)
                scene_.jitter = scene_jitter(presented_frames_, scene_.width, scene_.output);
#endif
            scene_.frame = presented_frames_;
            scene_.depth = 0;
        }
        const std::string_view pairs(scene_pairs_);
        if (matches_triangle(pairs.substr(0, 33))) scene_.depth = state.depth.serial;
        // A colour pass can double as a direct resolve at lower dynamic
        // resolutions. Only replace it when the output grows on both axes.
        bool resolve_pair = false;
        for (size_t i = 34; i + 33 <= pairs.size(); i += 34)
            if (matches_triangle(pairs.substr(i, 33))) resolve_pair = true;
        scene_.resolving = indexed && !depth && !predicated_ && !physical_stores && !level &&
            key.target_count == 1 && target.format == DXGI_FORMAT_R11G11B10_FLOAT &&
            resolve_pair && read_draw<p_draw_idx>(payload).count == 3;
        scene_.color = 0;
    }
    const bool feedback = bind_guest_resources(bindings, state, base_instance, nullptr, trace_inputs, nullptr,
        read_only_depth, color_slots, writes_tiles, overwrite, compiled.gather ? &gather : nullptr);
    if (scene_.resolving) {
        scene_.resolving = false;
        if (scene_.depth && spatial_frame_ != presented_frames_ && frame_info_.upscaler == Upscaler::off &&
            targets_.contains(scene_.color) && depth_targets_.contains(scene_.depth)) {
            auto &src = targets_.at(scene_.color);
            const auto &z = depth_targets_.at(scene_.depth)->second;
            const auto w = src.width(0), h = src.height(0), ow = target.width(0), oh = target.height(0);
            if (src.format == target.format && src.mips == 1 && src.slices == 1 &&
                w == z.width(0) && h == z.height(0) && w < ow && h < oh && w >= 64 && h >= 64) {
                frame_info_ = {Upscaler::off, w, h};
                if (spatial_upscale_) {
                    if (spatial_frame_ == UINT64_MAX || tracing_frame())
                        std::fprintf(stderr, "[nvn] %s scene %ux%u -> %ux%u\n", use_sgsr_ ? "SGSR 1" : use_hexagon_ ? "Hexagon" : "FSR 1", w, h, ow, oh);
                    if (use_sgsr_) remember_sgsr_scene(w, h, ow, oh);
                    spatial_resolve(src, target, scene_intermediate_, {0,0,0,int(w),int(h),1},
                                    {0,0,0,int(ow),int(oh),1}, false);
                    spatial_frame_ = presented_frames_;
                    return;
                }
            }
        }
#ifdef NVN_D3D12_FSR3
        if (temporal_requested_ && temporal_scene(target)) return;
#endif
    }
    if (track_writer && feedback) {
        tile_writers_.push_back({writer.ibuf, writer.count, feedback_group_});
        if (unmarked && timing_.trace_hitches && presented_frames_ % 120 == 0)
            std::printf("[timing] Frame %llu unmarked feedback writer with %d indices\n",
                        static_cast<unsigned long long>(presented_frames_ + 1), writer.count);
    }
    if (doubles_z && overwrite && exchanged_) {
        exchanged_xyz_ = true;
        if (timing_.trace_hitches && presented_frames_ % 120 == 0)
            std::printf("[timing] Frame %llu XYZ feedback overwrite\n", static_cast<unsigned long long>(presented_frames_ + 1));
    }
    const bool probe = delay_feedback_ && !prior_feedback_.empty();
    delay_feedback_ = false;
    if (compiled.gather) {
        list_.call<&GraphicsList::SetPipelineState>(gather.complete() ? compiled.gather.Get() : compiled.normal.Get());
        if (timing_.trace_hitches && presented_frames_ % 120 == 0)
            std::printf("[timing] Frame %llu gather extents %s for %.*s\n",
                        static_cast<unsigned long long>(presented_frames_ + 1),
                        gather.complete() ? "matched" : "fallback", int(fragment.name.size()), fragment.name.data());
    }
    const auto emit_started = timing_.now();
    // Binding creates the exact uniform snapshots consumed by this draw.
    // A first use on this depth slice may have no prior upload to inspect.
    std::span<const uint32_t> projected;
    if (projection_slot != UINT_MAX)
        projected = project_positions(read_draw<p_draw_idx>(payload), state.vertex_buffers[projection_slot],
                                      vertices[projection_slot].BufferLocation, state, vertex);
    for (unsigned i = 0; i < key.target_count; ++i) {
        auto *color = color_targets[i];
        if (!color) continue;
        transition(*color, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto &attachment = state.colors[i];
        color->mark_written(attachment.level + attachment.slice * color->mips, true);
    }
    if (depth) transition(*depth, read_only_depth ? sampled_depth_read : D3D12_RESOURCE_STATE_DEPTH_WRITE);
    set_draw_region(target, state.region, level);
    if (!rasterize) {
        const D3D12_RECT empty{};
        list_.record([value = empty](auto *list) { list->RSSetScissorRects(1, &value); });
    }
#ifdef NVN_D3D12_FSR3
    // Shift raster samples together for the depth prepass and subsequent
    // geometry. Leave fullscreen processing, shadow maps and the HUD alone.
    if (scene_.width && scene_.last + 1 == presented_frames_ && depth && !level &&
        depth->layout.sampled == DXGI_FORMAT_R32_FLOAT && state.depth_stencil.dt &&
        state.depth_stencil.df != NVN_DEPTH_FUNC_ALWAYS && state.region.viewport.n == 1 &&
        target.width(0) == scene_.width && target.height(0) == scene_.height &&
        state.near_minus_w && !state.region.lower_left) {
        const auto &v = state.region.viewport.v[0];
        if (!v[0] && !v[1] && v[2] == scene_.width && v[3] == scene_.height) {
            const D3D12_VIEWPORT shifted{scene_.jitter[0], scene_.jitter[1], v[2], v[3],
                                         state.region.depth.n, state.region.depth.f};
            list_.record([value = shifted](auto *list) { list->RSSetViewports(1, &value); });
            ++scene_.shifted[state.depth.serial];
        }
    }
#endif
    list_.targets(key.target_count, rtvs.data(), depth ? &dsv : nullptr);
    const float alpha = state.blend_color.rgba[3];
    const float replicated[]{alpha, alpha, alpha, alpha};
    std::array<float, 4> blend;
    std::copy_n(replicate_blend_alpha(key) ? replicated : state.blend_color.rgba, 4, blend.begin());
    list_.record([blend](auto *list) { list->OMSetBlendFactor(blend.data()); });
    if (depth && state.depth_stencil.st) list_.call<&GraphicsList::OMSetStencilRef>(stencil_ref);
    list_.call<&GraphicsList::IASetPrimitiveTopology>(topology.topology);
    const bool sample_draw = gpu_pass_open_ && (gpu_draw_pass_ == UINT_MAX || gpu_passes_.size() == gpu_draw_pass_) &&
                             gpu_timing_used_ <= gpu_timing_slots - 2;
    if (sample_draw) {
        gpu_draws_.push_back({gpu_timing_used_, prefix_draws_, std::string(vertex.name), std::string(fragment.name),
                              state.depth_stencil.dt ? unsigned(state.depth_stencil.df) : 0u, state.channels.mask});
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_);
        gpu_timing_used_ += 2;
    }
    if (observe) end_occlusion();
    if (probe) {
        if (!visibility_heap_) {
            const D3D12_QUERY_HEAP_DESC heap{D3D12_QUERY_HEAP_TYPE_OCCLUSION, 1, 0};
            check(device_->CreateQueryHeap(&heap, IID_PPV_ARGS(&visibility_heap_)), "Create visibility query");
            visibility_result_.state = D3D12_RESOURCE_STATE_COPY_DEST;
            visibility_result_.gpu = buffer(8, D3D12_HEAP_TYPE_DEFAULT, visibility_result_.state);
        }
        list_.call<&GraphicsList::SetPipelineState>(compiled.visibility.Get());
        list_.call<&GraphicsList::BeginQuery>(visibility_heap_.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0);
        counting_ = false;
        emit_draw(payload, indexed, true, byte_restart, vertex.name, fragment.name, compact, projected);
        counting_ = true;
        list_.call<&GraphicsList::EndQuery>(visibility_heap_.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0);
        transition(visibility_result_, D3D12_RESOURCE_STATE_COPY_DEST);
        list_.call<&GraphicsList::ResolveQueryData>(visibility_heap_.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0, 1,
                                                    visibility_result_.gpu.Get(), 0);
        copy_visible_feedback(false);
        list_.call<&GraphicsList::SetPipelineState>(compiled.normal.Get());
    }
    // Consume only adjacent direct draws. Any state, query, barrier or
    // control-flow record ends the run before its effects become visible.
    p_draw_idx batch;
    if (compiled.consecutive_instances && indexed && !base_instance && !feedback && !writes_tiles &&
        !compiled.gather && !observe && !predicated_ && !trace_inputs && !sample_draw && !trace_dred_ &&
        primitive == NVN_DRAW_PRIMITIVE_TRIANGLES && payload.size() == offsetof(p_draw_idx, ind)) {
        batch = read_draw<p_draw_idx>(payload);
        constexpr size_t size = sizeof(op_hdr) + offsetof(p_draw_idx, ind);
        if (batch.instances == 1) {
            while (records.size() >= size && batch.instances < INT_MAX) {
                const auto next = read_payload<op_hdr>(records.first(sizeof(op_hdr)));
                if (next.op != OP_DRAW_IDX || next.size != size) break;
                const auto draw = read_draw<p_draw_idx>(records.subspan(sizeof(op_hdr), size - sizeof(op_hdr)));
                if (draw.instances != 1 || draw.base_instance != batch.instances || draw.prim != batch.prim ||
                    draw.itype != batch.itype || draw.count != batch.count || draw.base_vertex != batch.base_vertex ||
                    draw.ibuf != batch.ibuf) break;
                records = records.subspan(size);
                ++batch.instances;
                ++prefix_draws_;
            }
            if (batch.instances > 1) {
                if (timing_.trace_hitches && presented_frames_ % 120 == 0)
                    std::printf("[timing] Frame %llu grouped %d instances for %.*s\n",
                                static_cast<unsigned long long>(presented_frames_ + 1), batch.instances,
                                int(vertex.name.size()), vertex.name.data());
                payload = std::as_bytes(std::span(&batch, 1));
            }
        }
    }
    if (compiled.affine && indexed && nesting <= 14 && guest_access_.recording && depth &&
        state.depth_stencil.dw && !state.depth_stencil.st && !key.strip_cut && !predicated_ &&
        !compact && projection_slot == UINT_MAX && !trace_dred_ && !tracing_frame() &&
        !sample_draw && !timing_.profile_sizes && primitive == NVN_DRAW_PRIMITIVE_TRIANGLES &&
        payload.size() == offsetof(p_draw_idx, ind) && batch_affine(payload, records, state, compiled, batch))
        payload = std::as_bytes(std::span(&batch, 1));
    emit_draw(payload, indexed, true, byte_restart, vertex.name, fragment.name, compact, projected);
    if (observe && query_open_) {
        end_occlusion();
        visibility_samples_.push_back(samples_.end - 1);
    }
    if (sample_draw)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_draws_.back().slot + 1);
    timing_.draw_emit_cost += timing_.now() - emit_started;
    if (physical_stores) commit_physical_stores();

    // Visibility tests can reuse the input assembler and pipeline while
    // changing only root CBVs. Exclude geometry derived from uniforms.
    if (indexed && counting_ && read_only_depth && !state.depth_stencil.st && !key.target_count &&
        !physical_stores && !predicated_ && !point_geometry && !compiled.consecutive_instances &&
        !compact && projection_slot == UINT_MAX && !trace_dred_ && !tracing_frame() && !sample_draw &&
        !timing_.profile_sizes && payload.size() == offsetof(p_draw_idx, ind) &&
        std::ranges::all_of(bindings.entries, [](const auto &entry) {
            return entry.direct_guest || entry.binding.kind == DMSH_VK_KIND_SUPPORT;
        })) {
        repeat.command = read_draw<p_draw_idx>(payload);
        if (repeat.command.count) repeat.bindings = &bindings;
    }
}

bool Replay::Device::covers_feedback_target(const p_draw_idx &cmd, const GuestPipelineKey &key,
                                            const ReplayState &state, const D3D12_VERTEX_BUFFER_VIEW &vertices, bool doubles_z)
{
    // The profiled vertex shader doubles XY. Its fragment shader has no
    // discard with alpha testing off. Check the actual uploaded triangle.
    const auto &ds = state.depth_stencil;
    const auto &vp = state.region.viewport.v[0];
    const auto &sc = state.region.scissor;
    const auto attr = std::bit_cast<va_st>(key.attributes[0]);
    if (ds.dt || ds.dw || ds.st || (state.color.blend_en & 1) || (key.mask & 7) != 7 ||
        key.lower_left || state.polygon.cull != NVN_FACE_BACK || state.polygon.front != NVN_FRONT_FACE_CCW ||
        vp[0] || vp[1] || vp[2] != 1920 || vp[3] != 1080 || sc.x || sc.y || sc.w != 1920 || sc.h != 1080 ||
        cmd.ind || cmd.base_vertex || cmd.instances != 1 || cmd.count != 3 ||
        cmd.prim != NVN_DRAW_PRIMITIVE_TRIANGLES || cmd.itype != NVN_INDEX_TYPE_UNSIGNED_BYTE ||
        attr.stream || attr.offset || attr.fmt != NVN_FORMAT_RGBA16F || key.divisors[0] ||
        vertices.StrideInBytes != 16 || vertices.SizeInBytes != 48 || !project_positions_)
        return false;
    constexpr uint8_t indices[]{0, 2, 1};
    if (std::memcmp(guest_bytes(cmd.ibuf, 3).data(), indices, 3)) return false;
    // Half precision XY gives clip positions (-1,1), (3,1), (-1,-3).
    constexpr uint32_t xy[]{0x3800b800, 0x38003e00, 0xbe00b800};
    for (const auto &page : upload_pages_) {
        const auto offset = vertices.BufferLocation - page.resource->GetGPUVirtualAddress();
        if (offset > page.used || page.used - offset < 48) continue;
        for (unsigned i = 0; i < 3; ++i) {
            if (std::memcmp(page.memory + offset + i * 16, &xy[i], sizeof(xy[i]))) return false;
            if (doubles_z) {
                // Binary16 Z in [0, 0.5] stays in clip space under either depth convention.
                uint16_t z;
                std::memcpy(&z, page.memory + offset + i * 16 + 4, sizeof(z));
                if (z > 0x3800 && z != 0x8000) return false;
            }
        }
        return true;
    }
    return false;
}

void Replay::Device::exchange_feedback(ColorTarget &target, unsigned slot)
{
    auto &spare = feedback_spares_[slot];
    target.gpu.Swap(spare.color);
    target.placement.swap(spare.placement);
    device_->CreateRenderTargetView(target.gpu.Get(), nullptr, target.view());
    ++sampled_binding_epoch_;
}

ID3D12Resource *Replay::Device::rotate_feedback(ColorTarget &target)
{
    auto &spare = feedback_spares_[exchanged_];
    if (!spare.color) {
        const auto desc = target.gpu->GetDesc();
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&spare.color))))
            return nullptr;
    }
    // Both resources are shader-readable at the exchange. The normal
    // attachment transition prepares the new one for the full overwrite.
    transition(target, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    exchange_feedback(target, exchanged_++);
    spare.target = &target;
    if (timing_.trace_hitches && presented_frames_ % 120 == 0)
        std::printf("[timing] Frame %llu full feedback overwrite\n",
                    static_cast<unsigned long long>(presented_frames_ + 1));
    return spare.color.Get();
}

bool Replay::Device::copy_predicated_snapshot(ColorTarget &target, ID3D12Resource *image)
{
    if (!predicate_feedback_ || target.feedback_group != feedback_group_ || !prior_feedback_.empty())
        return false;
    target.feedback_group = 0;
    if (!feedback_resolved_) {
        for (auto &writer : tile_writers_)
            if (writer.group == feedback_group_) writer.consumed = true;
        // A counter reset, report or command list split can end the query
        // before the last writer. In that case take the full copy.
        if (!query_open_ || samples_.end != feedback_query_) return false;
        end_occlusion();
        if (!tile_writers_.empty() && tile_writers_.back().group == feedback_group_)
            tile_queries_.emplace_back(feedback_group_, feedback_query_);
        if (tile_group_ == feedback_group_) {
            transition(feedback_tiles_, D3D12_RESOURCE_STATE_PREDICATION);
        } else {
            if (!feedback_predicate_.gpu) {
                feedback_predicate_.state = D3D12_RESOURCE_STATE_COPY_DEST;
                feedback_predicate_.gpu = buffer(8, D3D12_HEAP_TYPE_DEFAULT, feedback_predicate_.state);
            }
            transition(feedback_predicate_, D3D12_RESOURCE_STATE_COPY_DEST);
            list_.call<&GraphicsList::ResolveQueryData>(occlusion_pages_[feedback_query_ / 64].queries.Get(),
                                                        D3D12_QUERY_TYPE_OCCLUSION, UINT(feedback_query_ % 64), 1,
                                                        feedback_predicate_.gpu.Get(), 0);
            transition(feedback_predicate_, D3D12_RESOURCE_STATE_PREDICATION);
        }
        feedback_resolved_ = true;
        if (timing_.trace_hitches)
            std::printf(tile_group_ == feedback_group_ ? "[timing] Frame %llu feedback tiles query %zu\n" :
                                                        "[timing] Frame %llu feedback predicate query %zu\n",
                        static_cast<unsigned long long>(presented_frames_ + 1), feedback_query_);
    }
    if (tile_group_ == feedback_group_) {
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = target.gpu.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        auto dst = src;
        dst.pResource = image;
        for (UINT tile = 0; tile < tile_count; ++tile) {
            const UINT x = tile % 4 * 480, y = tile / 4 * 270;
            const D3D12_BOX box{x, y, 0, x + 480, y + 270, 1};
            list_.call<&GraphicsList::SetPredication>(feedback_tiles_.gpu.Get(), tile * sizeof(uint64_t),
                                                      D3D12_PREDICATION_OP_EQUAL_ZERO);
            list_.record([dst, x, y, src, box](auto *list) {
                list->CopyTextureRegion(&dst, x, y, 0, &src, &box);
            });
        }
    } else {
        list_.call<&GraphicsList::SetPredication>(feedback_predicate_.gpu.Get(), 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
        list_.call<&GraphicsList::CopyResource>(image, target.gpu.Get());
    }
    list_.call<&GraphicsList::SetPredication>(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
    return true;
}

void Replay::Device::copy_visible_feedback(bool inverse)
{
    if (timing_.trace_hitches && presented_frames_ % 120 == 0)
        std::printf("[timing] Frame %llu feedback visibility %s\n",
                    static_cast<unsigned long long>(presented_frames_ + 1), inverse ? "reuse" : "probe");
    transition(visibility_result_, D3D12_RESOURCE_STATE_PREDICATION);
    for (const auto &[src, dst] : prior_feedback_) {
        if (src->slices != 1 || src->mips != 1 || src->volume) continue;
        const auto before = src->state;
        transition(*src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(dst, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        list_.call<&GraphicsList::SetPredication>(visibility_result_.gpu.Get(), 0, inverse ?
                                                  D3D12_PREDICATION_OP_NOT_EQUAL_ZERO : D3D12_PREDICATION_OP_EQUAL_ZERO);
        list_.call<&GraphicsList::CopyResource>(dst, src->gpu.Get());
        list_.call<&GraphicsList::SetPredication>(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
        transition(*src, before);
        transition(dst, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    }
    conditional_feedback_ = !inverse;
}

ID3D12Resource *Replay::Device::copy_feedback(ColorTarget &target, bool dimensions_only)
{
    auto *source = target.gpu.Get();
    const auto before = target.state;
    const bool timed = !dimensions_only && gpu_timing_used_ && gpu_timing_used_ + 2 <= gpu_timing_slots;
    if (timed)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    else if (!dimensions_only && gpu_timing_used_)
        ++timing_.gpu_feedback_omitted;
    auto [entry, first] = feedback_by_source_.try_emplace(source);
    auto &image = entry->second;
    if (first) {
        auto desc = source->GetDesc();
        // A sample-only allocation can use a different layout from the
        // render target. Preserve color renderability for the copy without
        // inheriting depth, UAV or shader-resource restrictions.
        desc.Flags = match_feedback_layout_ ? desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
                                           : D3D12_RESOURCE_FLAG_NONE;
        const FeedbackShape shape{desc.Dimension, desc.Alignment, desc.Width, desc.Height, desc.DepthOrArraySize,
                                  desc.MipLevels, desc.Format, desc.SampleDesc.Count, desc.SampleDesc.Quality,
                                  desc.Layout, desc.Flags};
        auto available = feedback_available_.extract(shape);
        if (available.empty() && !idle_feedback_.empty()) {
            const auto idle = std::ranges::find_if(idle_feedback_, [&](const auto &entry) {
                return entry.node.key() == shape;
            });
            if (idle != idle_feedback_.end()) {
                // Return the snapshot to the normal reuse path. The first
                // copy per source in this segment always refreshes every mip.
                available = std::move(idle->node);
                idle_feedback_bytes_ -= idle->bytes;
                idle_feedback_.erase(idle);
                ++timing_.feedback_returns;
            }
        }
        if (available.empty()) {
            const auto started = timing_.now();
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            ComPtr<ID3D12Resource> snapshot;
            check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr, IID_PPV_ARGS(&snapshot)), "Create NVN feedback snapshot");
            image = snapshot.Get();
            feedback_in_use_.emplace(shape, std::move(snapshot));
            timing_.feedback_creation += timing_.now() - started;
            ++timing_.feedback_builds;
        } else {
            image = available.mapped().Get();
            feedback_in_use_.insert(std::move(available));
            if (dimensions_only) return image;
            transition(image, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            ++timing_.feedback_reuses;
        }
        if (dimensions_only) {
            transition(image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
            return image;
        }
    } else {
        if (dimensions_only) return image;
        // Each draw still needs the latest pixels. Order the overwrite after the
        // previous draw's shader reads, keeping distinct sources independent.
        transition(image, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        ++timing_.feedback_reuses;
    }
    if (delay_feedback_ && target.slices == 1 && target.mips == 1 && !target.volume) {
        target.feedback_group = 0;
        transition(image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
        if (timed) list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
        return image;
    }
    transition(source, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
    // The prior snapshot still contains every other slice and mip.
    // Depth/stencil planes and 3D W slices do not use this indexing.
    const bool array = target.slices > 1 && !target.volume;
    if (array && !first && target.dirty_count && target.dirty_count <= target.feedback_dirty.size() &&
        target.dirty_count < target.slices * target.mips) {
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = source;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        auto dst = src;
        dst.pResource = image;
        for (unsigned i = 0; i < target.dirty_count; ++i) {
            src.SubresourceIndex = dst.SubresourceIndex = target.feedback_dirty[i];
            list_.record([dst, src](auto *list) { list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); });
        }
    } else if (first || !copy_predicated_snapshot(target, image)) {
        list_.call<&GraphicsList::CopyResource>(image, source);
    }
    if (array) target.dirty_count = 0;
    transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE, before);
    transition(image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    if (timed)
        list_.call<&GraphicsList::EndQuery>(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    return image;
}

void Replay::Device::copy_color_to_readback(ColorTarget &target)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {target.gpu.Get(), 0, target.state,
                          D3D12_RESOURCE_STATE_COPY_SOURCE};
    list_.record([value = barrier](auto *list) { list->ResourceBarrier(1, &value); });
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = target.gpu.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = target.readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = target.footprint;
    list_.record([dst, src](auto *list) { list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); });
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    list_.record([value = barrier](auto *list) { list->ResourceBarrier(1, &value); });
}

// A counter can span reports and command lists. Keep a range of queries
// since the last reset and fold completed segments into the queue's total.
void Replay::Device::begin_occlusion()
{
    if (!counting_ || query_open_) return;
    const auto index = samples_.end / 64;
    if (index == occlusion_pages_.size()) {
        TimestampPage page;
        const D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_OCCLUSION, 64, 0};
        check(device_->CreateQueryHeap(&desc, IID_PPV_ARGS(&page.queries)), "Create D3D12 occlusion heap");
        page.readback = buffer(64 * sizeof(uint64_t), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        check(page.readback->Map(0, nullptr, &page.mapped), "Map D3D12 occlusion results");
        occlusion_pages_.push_back(std::move(page));
    }
    list_.call<&GraphicsList::BeginQuery>(occlusion_pages_[index].queries.Get(), D3D12_QUERY_TYPE_OCCLUSION, samples_.end % 64);
    query_open_ = true;
}

void Replay::Device::end_occlusion()
{
    if (!query_open_) return;
    list_.call<&GraphicsList::EndQuery>(occlusion_pages_[samples_.end / 64].queries.Get(),
                                        D3D12_QUERY_TYPE_OCCLUSION, samples_.end % 64);
    ++samples_.end;
    query_open_ = false;
}

uint64_t Replay::Device::samples_passed(TimestampPage::Samples range) const
{
    auto total = range.initial;
    for (auto i = range.first; i < range.end; ++i)
        total += static_cast<const uint64_t *>(occlusion_pages_[i / 64].mapped)[i % 64];
    return total;
}

void Replay::Device::report_timestamp(std::span<const std::byte> payload)
{
    const auto [type, address] = read_payload<std::array<uint64_t, 2>>(payload);
    if (type != NVN_COUNTER_TYPE_TIMESTAMP && type != NVN_COUNTER_TYPE_TIMESTAMP_TOP &&
        type != NVN_COUNTER_TYPE_SAMPLES_PASSED)
        throw std::runtime_error("Unsupported NVN report counter type " + std::to_string(type));
    if (!guest_access_.writable || !guest_access_.writable(address, sizeof(NVNcounterData)))
        throw std::runtime_error("NVN timestamp report has an unwritable destination");
    if (!timestamp_frequency_)
        check(queue_->GetTimestampFrequency(&timestamp_frequency_), "Query D3D12 timestamp frequency");

    if (timestamp_page_ < timestamp_pages_.size() &&
        timestamp_pages_[timestamp_page_].used == timestamp_pages_[timestamp_page_].addresses.size())
        ++timestamp_page_;
    if (timestamp_page_ == timestamp_pages_.size()) {
        TimestampPage page;
        D3D12_QUERY_HEAP_DESC desc{};
        desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        desc.Count = static_cast<UINT>(page.addresses.size());
        check(device_->CreateQueryHeap(&desc, IID_PPV_ARGS(&page.queries)), "Create D3D12 timestamp heap");
        page.readback = buffer(sizeof(page.addresses), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        check(page.readback->Map(0, nullptr, &page.mapped), "Map D3D12 timestamp readback");
        timestamp_pages_.push_back(std::move(page));
    }
    auto &page = timestamp_pages_[timestamp_page_];
    if (type == NVN_COUNTER_TYPE_SAMPLES_PASSED) {
        end_occlusion();
        counting_ = true;
        if (tracing_frame())
            std::fprintf(stderr, "[nvn] Sample report %#llx draws %u queries %zu..%zu initial %llu\n",
                         address, prefix_draws_, samples_.first, samples_.end, samples_.initial);
        if (samples_.end != samples_.first || samples_.initial)
            pending_samples_[address] = samples_;
        else
            pending_samples_.erase(address);
        page.samples[page.used] = samples_;
    } else {
        pending_samples_.erase(address);
        page.samples[page.used] = {};
    }
    // D3D12 records timestamps at command boundaries for both NVN modes.
    list_.call<&GraphicsList::EndQuery>(page.queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, page.used);
    page.addresses[page.used++] = address;
    pending_timestamp_reports_.insert(address);
}

void Replay::Device::resolve_occlusion()
{
    while (resolved_occlusion_ < samples_.end) {
        auto &page = occlusion_pages_[resolved_occlusion_ / 64];
        const UINT first = static_cast<UINT>(resolved_occlusion_ % 64);
        const UINT count = static_cast<UINT>(std::min<size_t>(64 - first, samples_.end - resolved_occlusion_));
        list_.call<&GraphicsList::ResolveQueryData>(page.queries.Get(), D3D12_QUERY_TYPE_OCCLUSION, first, count,
                                                    page.readback.Get(), first * sizeof(uint64_t));
        resolved_occlusion_ += count;
    }
}

void Replay::Device::resolve_timestamps()
{
    for (auto &page : timestamp_pages_) {
        if (!page.used) break;
        if (page.resolved == page.used) continue;
        list_.call<&GraphicsList::ResolveQueryData>(page.queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, page.resolved,
            page.used - page.resolved, page.readback.Get(), page.resolved * sizeof(uint64_t));
        page.resolved = page.used;
    }
}

void Replay::Device::read_timestamps()
{
    for (const auto &page : timestamp_pages_) {
        if (!page.used) break;
        std::array<uint64_t, 64> values;
        std::memcpy(values.data(), page.mapped, page.used * sizeof(values[0]));
        if (timing_.profile_gpu && timestamp_page_ == 0 && page.used == 2 && values[1] >= values[0]) {
            timing_.guest_timestamp_pair_ms += 1000.0 * (values[1] - values[0]) / timestamp_frequency_;
            ++timing_.guest_timestamp_pairs;
        }
        for (UINT i = 0; i < page.used; ++i) {
            if (!guest_access_.writable(page.addresses[i], sizeof(NVNcounterData)))
                throw std::runtime_error("NVN timestamp report destination was decommitted");
            const auto ns = static_cast<uint64_t>(__uint128_t(values[i]) * 1000000000 / timestamp_frequency_);
            const NVNcounterData result{samples_passed(page.samples[i]), nvn_timestamp_from_ns(ns)};
            std::memcpy(reinterpret_cast<void *>(page.addresses[i]), &result, sizeof(result));
        }
    }
}

uint64_t Replay::Device::guest_program_serial(const prog_t *program, bool cache)
{
    if (!program) return 0;
    if (const auto cached = bound_programs_.find(program); cached != bound_programs_.end())
        return cached->second;
    uint64_t serial = 0;
    if (guest_access_.readable && guest_access_.readable(reinterpret_cast<uint64_t>(program), sizeof(prog_t)))
        serial = program->serial;
    if (cache) bound_programs_.emplace(program, serial);
    return serial;
}

// A scoped comparison can stay entirely on the GPU if only draw commands
// consume it. Leave clears, dispatch, calls and persistent conditions to the
// CPU path. The comparison ends at the next SetRenderEnable command.
static bool scoped_draw_condition(std::span<const std::byte> records)
{
    while (records.size() >= sizeof(op_hdr)) {
        const auto header = read_payload<op_hdr>(records.first(sizeof(op_hdr)));
        if (header.size < sizeof(op_hdr) || header.size > records.size()) return false;
        switch (header.op) {
        case OP_RENDER_COND: return true;
        case OP_END: case OP_JUMP: case OP_CALL: case OP_CLEAR_TEX: case OP_CLEAR_COLOR:
        case OP_CLEAR_DS: case OP_DISPATCH: case OP_DRAW_TEX: return false;
        }
        records = records.subspan(header.size);
    }
    return false;
}

void Replay::Device::replay(std::span<const std::byte> records, ReplayState &state, PipelineScan *scan, unsigned depth)
{
    const bool scanning = scan && scan->active;
    DepthQueryDraw repeat;
    auto segment = reinterpret_cast<uint64_t>(records.data());
    std::unordered_set<uint64_t> visited;
    while (records.size() >= sizeof(op_hdr)) {
        auto header = read_payload<op_hdr>(records.first(sizeof(op_hdr)));
        if (header.size < sizeof(op_hdr) || header.size > records.size() || header.size % 8)
            throw std::runtime_error("Invalid NVN record header");
        auto payload = records.subspan(sizeof(op_hdr), header.size - sizeof(op_hdr));
        records = records.subspan(header.size);
        // The scan follows pipeline state only. Never issue commands, inspect
        // conditional counters, update guest memory or allocate attachments.
        if (scanning) {
            // Allow a whole new pass to compile together, but bound the
            // speculative work a single submission can queue.
            if (scan->queued >= 96) return;
            switch (header.op) {
            case OP_CALL: case OP_JUMP: case OP_END: case OP_BIND_PROGRAM:
            case OP_BIND_VATTR: case OP_BIND_VSTREAM: case OP_PRIM_RESTART:
            case OP_POLY_OFFSET: case OP_DEPTH_CLAMP: case OP_RAST_DISCARD:
            case OP_STENCIL: case OP_BIND_STATE: case OP_SET_RT:
            case OP_DRAW: case OP_DRAW_IDX:
                break;
            default:
                continue;
            }
        }
        // Only direct indexed draws, uniform rebinding and counter records
        // preserve this state. Calls and jumps also end the local run.
        if (repeat.bindings && header.op != OP_BIND_UBO_SMALL && header.op != OP_BIND_UBO &&
            header.op != OP_REPORT_COUNTER && header.op != OP_RESET_COUNTER &&
            !(header.op == OP_DRAW_IDX && payload.size() == offsetof(p_draw_idx, ind)))
            repeat.bindings = nullptr;
        const auto opcode_started = scanning ? 0 : timing_.now();
        if (!scanning && !prior_feedback_.empty()) {
            switch (header.op) {
            case OP_BARRIER: case OP_SET_RT: case OP_CLEAR_COLOR: case OP_CLEAR_DS:
            case OP_CLEAR_TEX: case OP_COPY_B2T: case OP_COPY_T2T: case OP_DISPATCH: case OP_DLSS:
                prior_feedback_.clear();
                break;
            }
        }
        switch (header.op) {
        case OP_JUMP: {
            const auto next = read_payload<uint64_t>(payload);
            if (!records.empty() || !guest_access_.continuation || !visited.insert(segment).second)
                throw std::runtime_error("Invalid NVN command segment chain");
            records = guest_access_.continuation(segment, next);
            if (records.empty()) throw std::runtime_error("Expired NVN command segment");
            segment = next;
            break;
        }
        case OP_CALL: {
            if (!guest_access_.recording || depth == 16)
                throw std::runtime_error("NVN command list call exceeds supported nesting");
            const auto called = guest_access_.recording(read_payload<uint64_t>(payload));
            if (called.empty()) throw std::runtime_error("NVN command list call references an expired handle");
            replay(called, state, scan, depth + 1);
            break;
        }
        case OP_COPY_B2B: copy(read_payload<p_copy_b2b>(payload)); break;
        case OP_COPY_B2T:
            if (buffers_.empty()) copy_guest_texture_buffer(payload, state.copy_row_stride, true);
            else copy_texture(payload);
            break;
        case OP_COPY_T2B: copy_guest_texture_buffer(payload, state.copy_row_stride, false); break;
        case OP_COPY_STRIDE: {
            const auto stride = read_payload<p_copy_stride>(payload);
            if (!stride.image) state.copy_row_stride = stride.stride;
            break;
        }
        case OP_COPY_T2T: copy_textures(payload); break;
        case OP_DLSS: evaluate_dlss(payload); break;
        case OP_CLEAR_TEX: if (state.draw_enabled) clear_texture(payload); break;
        case OP_CLEAR_BUF: fill(read_payload<p_clear_buf>(payload)); break;
        case OP_REPORT_COUNTER: report_timestamp(payload); break;
        case OP_RESET_COUNTER:
            if (read_payload<uint64_t>(payload) != NVN_COUNTER_TYPE_SAMPLES_PASSED)
                throw std::runtime_error("Unsupported NVN counter reset");
            end_occlusion();
            counting_ = true;
            samples_ = {samples_.end, samples_.end, 0};
            break;
        case OP_SIGNAL_EVENT: {
            const auto event = read_payload<p_wait_event>(payload);
            const auto address = reinterpret_cast<uint64_t>(event.val);
            if (!guest_access_.writable || address % std::atomic_ref<uint32_t>::required_alignment ||
                !guest_access_.writable(address, sizeof(uint32_t)) || event.mode > NVN_EVENT_SIGNAL_MODE_ADD)
                throw std::runtime_error("Invalid NVN signal event");
            // Publish signals in command order with the segment's GPU readbacks.
            // A signal alone does not require a round trip to the CPU.
            pending_events_.push_back(event);
            break;
        }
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
                update_guest(address, payload.subspan(reserved, bytes));
            }
            break;
        }
        case OP_BARRIER: {
            const auto bits = read_payload<uint32_t>(payload);
            if (tracing_frame()) std::fprintf(stderr, "[nvn] Barrier %#x\n", bits);
            if (bits) {
                // The supported draws use explicit transitions for data that
                // changes resource usage. Conservatively order all UAV writes
                // for any NVN barrier mask, including SDK-private bits.
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                list_.record([value = barrier](auto *list) { list->ResourceBarrier(1, &value); });
            }
            break;
        }
        case OP_BIND_PROGRAM: {
            const auto binding = read_payload<p_bind_program>(payload);
            constexpr unsigned known_stages = NVN_SHADER_STAGE_ALL_GRAPHICS_BITS | NVN_SHADER_STAGE_COMPUTE_BIT;
            if (binding.stages & ~known_stages)
                throw std::runtime_error("Unsupported NVN program stage mask " + std::to_string(binding.stages));
            const auto serial = guest_program_serial(binding.prog, !scanning);
            if (binding.stages & NVN_SHADER_STAGE_COMPUTE_BIT) {
                state.compute = binding.prog;
                state.compute_serial = serial;
            }
            if (binding.stages & NVN_SHADER_STAGE_VERTEX_BIT) {
                const auto program = guest_programs_.find(serial);
                // An NVN program with only a pixel shader leaves the Maxwell vertex stage bound.
                if (program == guest_programs_.end() || !program->second.vertex.code.empty()) {
                    state.vertex = binding.prog;
                    state.vertex_serial = serial;
                }
            }
            if (binding.stages & NVN_SHADER_STAGE_FRAGMENT_BIT) {
                state.fragment = binding.prog;
                state.fragment_serial = serial;
            }
            break;
        }
        case OP_BIND_VBUF1: {
            const auto binding = read_payload<p_bind_vbuf1>(payload);
            state.vertex_buffers.at(binding.index) = {binding.addr, binding.size};
            break;
        }
        case OP_BIND_VATTR:
            state.attributes = read_vertex_state<p_bind_vattr>(payload);
            break;
        case OP_BIND_VSTREAM:
            state.streams = read_vertex_state<p_bind_vstream>(payload);
            break;
        case OP_BIND_UBO: {
            const auto binding = read_payload<p_bind_buf>(payload);
            state.uniform_buffers.at(binding.stage).at(binding.index) = {binding.addr, binding.size};
            break;
        }
        case OP_BIND_UBO_SMALL: {
            const auto binding = read_payload<p_bind_ubo_small>(payload);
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
        case OP_BIND_SSBO: {
            const auto binding = read_payload<p_bind_buf>(payload);
            state.storage_buffers.at(binding.stage).at(binding.index) = {binding.addr, binding.size};
            break;
        }
        case OP_DISPATCH: {
            if (!state.draw_enabled) break;
            const auto program = compute_programs_.find(state.compute);
            if (program == compute_programs_.end()) {
                const auto translated = guest_programs_.find(state.compute_serial);
                if (translated != guest_programs_.end() && !translated->second.compute.code.empty()) {
                    dispatch_guest(read_payload<p_dispatch>(payload), translated->second, state);
                    break;
                }
                throw std::runtime_error("Unregistered NVN compute program");
            }
            const auto &range = state.storage_buffers[NVN_SHADER_STAGE_COMPUTE][0];
            dispatch(read_payload<p_dispatch>(payload), program->second.Get(),
                     {NVN_SHADER_STAGE_COMPUTE, 0, range.address, range.size});
            break;
        }
        case OP_PRIM_RESTART: state.restart = read_payload<p_prim_restart>(payload); break;
        case OP_POLY_OFFSET: state.offset = read_payload<p_poly_offset>(payload); break;
        case OP_ALPHA_REF: state.alpha_ref = read_payload<p_alpha_ref>(payload).ref; break;
        case OP_BLEND_COLOR: state.blend_color = read_payload<p_blend_color>(payload); break;
        case OP_DEPTH_CLAMP: state.depth_clamp = read_payload<p_depth_clamp>(payload).on != 0; break;
        case OP_RAST_DISCARD: state.discard = read_payload<p_rast_discard>(payload).on != 0; break;
        case OP_STENCIL: {
            const auto stencil = read_prefix<p_stencil>(payload);
            const int values[] = {stencil.value_mask, stencil.mask, stencil.ref};
            if (stencil.which < 0 || stencil.which > 2)
                throw std::runtime_error("Invalid NVN stencil field");
            if (stencil.face & NVN_FACE_FRONT) state.stencil[0][stencil.which] = values[stencil.which];
            if (stencil.face & NVN_FACE_BACK) state.stencil[1][stencil.which] = values[stencil.which];
            break;
        }
        case OP_RENDER_COND: {
            predicated_ = false;
            const auto predication = read_payload<p_render_cond>(payload);
            if (predication.mode == 2 || predication.mode == 3) {
                state.draw_enabled = predication.mode == 2;
            } else {
                if (predication.mode < 0 || predication.mode > 1 ||
                    predication.addr > UINT64_MAX - sizeof(NVNcounterData))
                    throw std::runtime_error("Invalid NVN conditional rendering record");
                if (pending_samples_.contains(predication.addr) ||
                    pending_samples_.contains(predication.addr + sizeof(NVNcounterData))) {
                    const auto other = predication.addr + sizeof(NVNcounterData);
                    const auto first = pending_samples_.find(predication.addr);
                    if (gpu_predication_ && first != pending_samples_.end() &&
                        first->second.initial == 0 && first->second.end == first->second.first + 1 &&
                        !pending_samples_.contains(other) && scoped_draw_condition(records) &&
                        (pending_timestamp_reports_.contains(other) || !read_payload<uint64_t>(guest_bytes(other, 8)))) {
                        const auto index = first->second.first;
                        if (!predicate_.gpu) {
                            predicate_.state = D3D12_RESOURCE_STATE_COPY_DEST;
                            predicate_.gpu = buffer(8, D3D12_HEAP_TYPE_DEFAULT, predicate_.state);
                        }
                        transition(predicate_, D3D12_RESOURCE_STATE_COPY_DEST);
                        list_.call<&GraphicsList::ResolveQueryData>(occlusion_pages_[index / 64].queries.Get(),
                            D3D12_QUERY_TYPE_OCCLUSION, index % 64, 1, predicate_.gpu.Get(), 0);
                        skip_when_ = predication.mode == NVN_CONDITIONAL_RENDER_MODE_RENDER_IF_EQUAL
                            ? D3D12_PREDICATION_OP_NOT_EQUAL_ZERO : D3D12_PREDICATION_OP_EQUAL_ZERO;
                        predicated_ = state.draw_enabled = true;
                        if (tracing_frame()) std::fprintf(stderr, "[nvn] GPU predicate query %zu\n", index);
                        break;
                    }
                    if (tracing_frame())
                        std::fprintf(stderr, "[nvn] Conditional sample read %#llx, queries %zu, draws %u\n",
                                     predication.addr, size_t(samples_.end), prefix_draws_);
                    finish_segment();
                    begin_segment();
                }
                const auto counter = [this](uint64_t address) {
                    if (pending_timestamp_reports_.contains(address)) return uint64_t{0};
                    return read_payload<uint64_t>(guest_bytes(address, sizeof(uint64_t)));
                };
                const bool equal = counter(predication.addr) == counter(predication.addr + sizeof(NVNcounterData));
                state.draw_enabled = predication.mode == NVN_CONDITIONAL_RENDER_MODE_RENDER_IF_EQUAL ? equal : !equal;
            }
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
        case OP_BIND_TEX: case OP_BIND_IMG: {
            constexpr auto binding_header = offsetof(p_bind_handles, h);
            if (payload.size() < binding_header) throw std::runtime_error("Truncated NVN texture bindings");
            p_bind_handles info{};
            std::memcpy(&info, payload.data(), binding_header);
            auto slots = header.op == OP_BIND_IMG ? std::span<uint64_t>(state.image_handles.at(info.stage))
                                                 : std::span<uint64_t>(state.texture_handles.at(info.stage));
            if (info.first < 0 || static_cast<size_t>(info.first) > slots.size() || info.n < 0 ||
                static_cast<size_t>(info.n) > std::size(info.h) ||
                static_cast<size_t>(info.n) > slots.size() - info.first)
                throw std::runtime_error("Invalid NVN texture binding range");
            const auto bytes = info.n * sizeof(info.h[0]);
            if (!bytes) break;
            const auto data = info.defer ? guest_bytes(info.src, bytes) : payload.subspan(binding_header);
            if (data.size() != bytes) throw std::runtime_error("Invalid NVN texture binding size");
            std::memcpy(slots.data() + info.first, data.data(), bytes);
            break;
        }
        case OP_BIND_STATE: {
            if (payload.size() < sizeof(int32_t))
                throw std::runtime_error("Invalid NVN state record");
            const auto kind = read_payload<int32_t>(payload.first(sizeof(int32_t)));
            auto data = payload.subspan(sizeof(kind));
            switch (kind) {
            case 0: {
                const auto blend = read_prefix<blend_st>(data);
                state.blend[blend.target] = blend;
                break;
            }
            case 1: state.color = read_payload<color_st>(data); break;
            case 2: state.channels = read_payload<chmask_st>(data); break;
            case 3: state.samples = read_prefix<ms_st>(data); break;
            case 4: state.polygon = read_payload<poly_st>(data); break;
            case 5: state.depth_stencil = read_prefix<ds_st>(data); break;
            default: throw std::runtime_error("Unsupported NVN state binding");
            }
            break;
        }
        case OP_SET_RT:
            if (scanning) {
                select_target(payload, state, scan);
                break;
            }
            timing_.pass_draws = 0;
            if (gpu_pass_open_) end_gpu_pass();
            // After a pair of cheap lists the tail can include a burst
            // of texture uploads. Let the GPU consume them at the next
            // safe pass boundary while the CPU prepares the rest.
            if (burst_submit_ && early_submission_.adaptive && !physical_map_.gpu &&
                upload_burst(prefix_limit_, prefixes_submitted_, timing_.uploads - uploads_at_prefix_)) {
                submit_prefix();
            } else if (prefixes_submitted_ < prefix_limit_ &&
                prefix_draws_ >= prefix_thresholds_[prefixes_submitted_] &&
                !physical_map_.gpu) {
                if (space_submits_ && early_submission_.adaptive && prefix_limit_ == 2 && !prefixes_submitted_)
                    prefix_thresholds_[1] = space_second_submit(previous_segment_draws_, prefix_draws_, prefix_thresholds_[1]);
                uploads_at_prefix_ = timing_.uploads;
                submit_prefix();
            }
            select_target(payload, state, nullptr);
            if (gpu_pass_frame_ == presented_frames_ + 1) start_gpu_pass(state);
            break;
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
            if (!state.draw_enabled) break;
            const auto clear = read_payload<p_clear_color>(payload);
            if (!(clear.mask & D3D12_COLOR_WRITE_ENABLE_ALL)) break;
            if (clear.index < 0 || static_cast<unsigned>(clear.index) >= state.target_count ||
                clear.mask != D3D12_COLOR_WRITE_ENABLE_ALL)
                throw std::runtime_error("Unsupported NVN color clear");
            const auto &attachment = state.colors[clear.index];
            if (!attachment.serial) throw std::runtime_error("NVN clear needs a bound color attachment");
            auto &target = targets_.at(attachment.serial);
            const auto rtv = target.view(attachment.slice, attachment.srgb, attachment.level);
            const auto rect = scissor_rect(state.region, target.width(attachment.level), target.height(attachment.level));
            if (rect.left == rect.right || rect.top == rect.bottom) break;
            transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list_->ClearRenderTargetView(rtv, clear.rgba, state.region.scissor_set ? 1 : 0,
                                         state.region.scissor_set ? &rect : nullptr);
            target.mark_written(attachment.level + attachment.slice * target.mips);
            break;
        }
        case OP_CLEAR_DS: {
            if (!state.draw_enabled) break;
            const auto clear = read_payload<p_clear_ds>(payload);
            if (!state.depth.serial ||
                ((clear.stencil_mask & 0xff) != 0 && (clear.stencil_mask & 0xff) != 0xff))
                throw std::runtime_error("Unsupported NVN depth or stencil clear");
            auto &target = depth_target(state.depth.serial);
            UINT flags = clear.depth_mask ? D3D12_CLEAR_FLAG_DEPTH : 0;
            if ((clear.stencil_mask & 0xff) && target.layout.stencil) flags |= D3D12_CLEAR_FLAG_STENCIL;
            const auto level = state.depth.level;
            const auto rect = scissor_rect(state.region, target.width(level), target.height(level));
            if (flags && rect.left < rect.right && rect.top < rect.bottom) {
                transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                list_->ClearDepthStencilView(target.view(state.depth.slice, false, state.depth.level),
                    static_cast<D3D12_CLEAR_FLAGS>(flags), clear.depth, static_cast<UINT8>(clear.stencil),
                    state.region.scissor_set ? 1 : 0, state.region.scissor_set ? &rect : nullptr);
            }
            break;
        }
        case OP_DRAW:
        case OP_DRAW_IDX:
            if (scanning || state.draw_enabled) {
                p_draw_idx resolved;
                if (header.op == OP_DRAW_IDX && payload.size() == sizeof(resolved)) {
                    resolved = read_payload<p_draw_idx>(payload);
                    if (resolved.ind && !resolved.mdi_cnt) {
                        // Pipeline discovery needs only primitive and index type.
                        if (scanning) resolved.ind = 0;
                        else if (!resolve_indexed_indirect(resolved)) break;
                        payload = std::as_bytes(std::span(&resolved, 1));
                    }
                }
                if (!scanning) {
                    // A single long pass can span multiple submission
                    // thresholds. Split before encoding the next draw so
                    // its complete binding state goes on the new list.
                    if (prefix_limit_ > 3 && !physical_map_.gpu && draw_prefix_due()) {
                        submit_prefix();
                        repeat.bindings = nullptr;
                    }
                    ++prefix_draws_;
                    if (repeat.bindings) {
                        if (!std::memcmp(&repeat.command, payload.data(), payload.size())) {
                            ++timing_.draws;
                            bind_guest_resources(*repeat.bindings, state, repeat.command.base_instance, nullptr, false);
                            issue_indexed(repeat.command, repeat.command.count);
                            break;
                        }
                        repeat.bindings = nullptr;
                    }
                }
                const auto program = graphics_programs_.find(state.vertex);
                const auto first = std::ranges::find_if(state.colors, [](const auto &color) { return color.serial != 0; });
                ColorTarget *target = nullptr;
                unsigned level = 0;
                if (first != state.colors.end()) {
                    target = scanning && scan->targets ? &scan->targets->colors[first - state.colors.begin()]
                                                       : &targets_.at(first->serial);
                    level = first->level;
                    if (!scanning && timing_.profile_sizes && ++timing_.pass_draws > timing_.busiest_draws) {
                        timing_.busiest_draws = timing_.pass_draws;
                        timing_.busiest_size = {target->width(level), target->height(level)};
                    }
                } else if (state.depth.serial) {
                    target = scanning && scan->targets ? &scan->targets->depth : &depth_target(state.depth.serial);
                    level = state.depth.level;
                }
                if (program == graphics_programs_.end()) {
                    ColorTarget no_attachments{};
                    if (!target) {
                        // Without an attachment only viewport and scissor limit coverage.
                        no_attachments.footprint.Footprint.Width = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
                        no_attachments.footprint.Footprint.Height = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
                        target = &no_attachments;
                    }
                    draw_guest(payload, header.op == OP_DRAW_IDX, *target, level, state, scan, records, repeat, depth);
                    break;
                }
                if (scanning) break;
                if (!target) throw std::runtime_error("NVN draw needs a registered D3D12 target");
                if (state.vertex != state.fragment || state.target_count != 1 || state.depth.serial)
                    throw std::runtime_error("Mismatched NVN preview graphics stages");
                const auto handle = state.texture_handles[NVN_SHADER_STAGE_FRAGMENT][0];
                auto *texture = handle && program->second.textured ?
                    &textures_.at(texture_handles_.at(handle)) : nullptr;
                draw(payload, header.op == OP_DRAW_IDX, &program->second, target, texture,
                     blend_mode(state.color, state.blend[0]), state.region);
            }
            break;
        case OP_END:
            if (!payload.empty() || !records.empty())
                throw std::runtime_error("Invalid NVN END record");
            return;
        default:
            throw std::runtime_error("Unsupported NVN opcode " + std::to_string(header.op));
        }
        if (!scanning && timing_.active && header.op != OP_CALL && header.op < timing_.opcode_cost.size()) {
            timing_.opcode_cost[header.op] += timing_.now() - opcode_started;
            ++timing_.opcode_calls[header.op];
        }
    }
    throw std::runtime_error("Missing NVN END record");
}

void Replay::Device::begin(bool presenting)
{
    if (!presenting) drain();
    if (!usable_) throw std::runtime_error("D3D12 queue is unavailable");
    if (!separate_present_ || presenting)
        check(complete_present_copy(), "Complete deferred presentation copy");
    if (separate_present_ && presenting != recording_present_) {
        // Only the present context may still be in flight. Game submissions
        // and readbacks complete synchronously on this same direct queue.
        if (!alternate_list_) {
            check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alternate_allocator_)),
                  "Create present command allocator");
            check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alternate_allocator_.Get(), nullptr,
                                             IID_PPV_ARGS(&alternate_list_)), "Create present command list");
            check(alternate_list_->Close(), "Close initial present command list");
        }
        allocator_.Swap(alternate_allocator_);
        list_.native().Swap(alternate_list_);
        descriptor_pages_.swap(alternate_pages_);
        recording_present_ = presenting;
    }
    check(allocator_->Reset(), "Reset command allocator");
    check(list_->Reset(allocator_.Get(), nullptr), "Reset command list");
    descriptor_page_ = 0;
    bound_views_ = nullptr;
    draw_breadcrumbs_.clear();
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
        // Switching visible heaps invalidates the bound descriptor tables.
        // Keep most draws in a segment on the same pair of heaps.
        page.view_count = std::max(views, 8192u);
        page.sampler_count = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
        if (samplers > page.sampler_count) throw std::runtime_error("NVN sampler table exceeds the D3D12 heap limit");
        const D3D12_DESCRIPTOR_HEAP_DESC view_desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, page.view_count,
                                                  D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC sampler_desc{D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, page.sampler_count,
                                                     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        check(device_->CreateDescriptorHeap(&view_desc, IID_PPV_ARGS(&page.views)), "Create NVN SRV page");
        check(device_->CreateDescriptorHeap(&sampler_desc, IID_PPV_ARGS(&page.samplers)), "Create NVN sampler page");
        page.view_step = device_->GetDescriptorHandleIncrementSize(view_desc.Type);
        page.sampler_step = device_->GetDescriptorHandleIncrementSize(sampler_desc.Type);
        page.view_cpu = page.views->GetCPUDescriptorHandleForHeapStart();
        page.view_gpu = page.views->GetGPUDescriptorHandleForHeapStart();
        page.sampler_cpu = page.samplers->GetCPUDescriptorHandleForHeapStart();
        page.sampler_gpu = page.samplers->GetGPUDescriptorHandleForHeapStart();
        timing_.heaps += 2;
        descriptor_pages_.push_back(std::move(page));
    }
    auto &page = descriptor_pages_[descriptor_page_];
    if (page.views.Get() != bound_views_) {
        ID3D12DescriptorHeap *heaps[]{page.views.Get(), page.samplers.Get()};
        list_.record([heaps](auto *list) { list->SetDescriptorHeaps(2, heaps); });
        bound_views_ = page.views.Get();
    }
    return page;
}

HRESULT Replay::Device::complete_present_copy() noexcept
{
    if (!pending_present_fence_) return S_OK;
    HRESULT result = S_OK;
    const auto completed = fence_->GetCompletedValue();
    if (completed == UINT64_MAX) {
        result = device_->GetDeviceRemovedReason();
    } else if (completed < pending_present_fence_) {
        const auto started = timing_.now();
        ++timing_.present_allocator_waits;
        result = fence_->SetEventOnCompletion(pending_present_fence_, nullptr);
        timing_.present_allocator_wait += timing_.now() - started;
    }
    if (SUCCEEDED(result)) {
        pending_present_fence_ = 0;
        pending_present_source_.Reset();
        pending_present_range_.reset();
        pending_present_backbuffer_.Reset();
    }
    return result;
}

bool Replay::Device::reserve_target_space(UINT64 bytes)
{
    const UINT64 budget = (retain_targets_ ? 256u : 64u) << 20;
    const size_t limit = retain_targets_ == 2 ? 320 : retain_targets_ ? 160 : 64;
    if (bytes > budget) return false;
    while (available_target_bytes_ > budget - bytes ||
           available_color_targets_.size() + available_depth_targets_.size() >= limit) {
        if (!retain_targets_) return false;
        // Preserve the current submission's working set. Only completed,
        // unused resources from an earlier submission may be displaced.
        const auto oldest = [](const auto &pool) {
            return std::ranges::min_element(pool, {}, [](const auto &entry) { return entry.second.retired_at; });
        };
        const auto color = oldest(available_color_targets_);
        const auto depth = oldest(available_depth_targets_);
        const auto c = color == available_color_targets_.end() ? pool_epoch_ : color->second.retired_at;
        const auto d = depth == available_depth_targets_.end() ? pool_epoch_ : depth->second.retired_at;
        if (c == pool_epoch_ && d == pool_epoch_) return false;
        ++timing_.target_evictions;
        if (c <= d) {
            available_target_bytes_ -= color->second.recycle_bytes;
            available_color_targets_.erase(color);
        } else {
            available_target_bytes_ -= depth->second.recycle_bytes;
            available_depth_targets_.erase(depth);
        }
    }
    return true;
}

void Replay::Device::retire_feedback()
{
    // Only unused snapshots from completed segments may enter this queue.
    // Keep the immediately preceding segment's fast path and budget separate.
    constexpr UINT64 budget = 64ull << 20;
    const auto drop_oldest = [&] {
        idle_feedback_bytes_ -= idle_feedback_.front().bytes;
        idle_feedback_.erase(idle_feedback_.begin());
    };
    while (!idle_feedback_.empty() && pool_epoch_ - idle_feedback_.front().retired_at >= 4800)
        drop_oldest();
    while (!feedback_available_.empty()) {
        auto node = feedback_available_.extract(feedback_available_.begin());
        const auto desc = node.mapped()->GetDesc();
        const auto bytes = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
        if (!bytes || bytes > budget) continue;
        while (idle_feedback_.size() >= 64 || idle_feedback_bytes_ > budget - bytes)
            drop_oldest();
        idle_feedback_.push_back({std::move(node), bytes, pool_epoch_});
        idle_feedback_bytes_ += bytes;
    }
    timing_.feedback_idle_peak = std::max(timing_.feedback_idle_peak, idle_feedback_bytes_);
}

void Replay::Device::release_unused_pools()
{
    // A resource used by the current command lists has already been removed
    // from its available pool and is held by the active submission.
    const auto started = timing_.now();
    const auto expire = [&](auto &pool, unsigned skips) {
        std::erase_if(pool, [&](const auto &entry) {
            const auto expiry = entry.second.retired_at + skips;
            if (pool_epoch_ < expiry) {
                if (retain_targets_) next_target_expiry_ = std::min(next_target_expiry_, expiry);
                return false;
            }
            available_target_bytes_ -= entry.second.recycle_bytes;
            return true;
        });
    };
    // Dynamic resolution can revisit an extent after several seconds.
    // Expiration bounds lifetime even when no newer sizes need the space.
    // Reuse or eviction can leave an early deadline. Recompute it on
    // that submission instead of walking both idle pools on every submit.
    if (!retain_targets_ || pool_epoch_ >= next_target_expiry_) {
        next_target_expiry_ = UINT64_MAX;
        expire(available_color_targets_, retain_targets_ ? target_lifetime_ : 1);
        expire(available_depth_targets_, retain_targets_ ? target_lifetime_ : 0);
    }
    if (pool_epoch_ >= layer_expiry_) {
        layer_expiry_ = UINT64_MAX;
        std::erase_if(idle_layers_, [&](const auto &entry) {
            const auto expiry = entry.second.retired_at + layer_lifetime;
            if (expiry > pool_epoch_) {
                layer_expiry_ = std::min(layer_expiry_, expiry);
                return false;
            }
            layer_bytes_ -= entry.second.recycle_bytes;
            return true;
        });
    }
    ++pool_epoch_;
    if (retain_feedback_) retire_feedback();
    feedback_available_.clear();
    available_shader_storage_.clear();
    timing_.pooled_release_cost += timing_.now() - started;
}

void Replay::Device::submit_uploads()
{
    // Order private uploads before the first consuming list on the same
    // direct queue. Retain their allocators through the segment fence.
    while (submitted_uploads_ < upload_commands_.size()) {
        ID3D12CommandList *upload = upload_commands_[submitted_uploads_++].list.Get();
        queue_->ExecuteCommandLists(1, &upload);
    }
}

void Replay::Device::execute(bool game_segment, bool defer_present, bool defer_game)
{
    const bool profile = game_segment && timing_.profile_gpu;
    const auto started = profile ? timing_.now() : 0;
    usable_ = false;
    check(list_->Close(), "Close command list");
    ID3D12CommandList *lists[] = {list_.Get()};
    submit_uploads();
    queue_->ExecuteCommandLists(1, lists);
    const auto signaled = queue_->Signal(fence_.Get(), ++fence_value_);
    if (FAILED(signaled)) print_device_removal(device_.Get(), list_.Get(), draw_breadcrumbs_);
    check(signaled, "Signal command fence");
    if (hexagon_) hexagon_->submitted(fence_value_);
    if (defer_present) {
        pending_present_fence_ = fence_value_;
        ++timing_.deferred_presents;
        usable_ = true;
        return;
    }
    const auto signaled_at = profile ? timing_.now() : 0;
    if (game_segment && pending_projection_) {
        try {
            prepare_projection();
        } catch (const std::exception &error) {
            std::fprintf(stderr, "[nvn] Projected positions unavailable: %s\n", error.what());
        }
    }
    if (game_segment && pending_mesh_) {
        try {
            prepare_positions();
        } catch (const std::exception &error) {
            // The original buffers are already submitted. A failed optional
            // upload must still go through the normal fence completion path.
            std::fprintf(stderr, "[nvn] Compact position cache unavailable: %s\n", error.what());
        }
    }
    if (game_segment && overlap_pool_release_) release_unused_pools();
    // A heap allocation can stall descriptor binding or pool release.
    // Finish both before asking the worker to refill during the fence wait.
    if (game_segment && refill_after_submit_) {
        refill_after_submit_ = false;
        const std::lock_guard lock(prefetch_lock_);
        if (!refill_target_heap_ && spare_count_ < spare_limit_) {
            refill_target_heap_ = true;
            prefetch_ready_.notify_one();
        }
    }
    const auto wait_started = profile ? timing_.now() : 0;
    if (defer_game) {
        pending_game_fence_ = fence_value_;
        if (profile) timing_.submit_cpu += signaled_at - started;
        usable_ = true;
        return;
    }
    const auto waited = fence_->SetEventOnCompletion(fence_value_, nullptr);
    if (FAILED(waited)) print_device_removal(device_.Get(), list_.Get(), draw_breadcrumbs_);
    check(waited, "Wait for command fence");
    if (profile) {
        timing_.submit_cpu += signaled_at - started;
        timing_.fence_wait += timing_.now() - wait_started;
    }
    const auto reason = device_->GetDeviceRemovedReason();
    if (FAILED(reason)) print_device_removal(device_.Get(), list_.Get(), draw_breadcrumbs_);
    check(reason, "Complete NVN submission");
    usable_ = true;
}

void Replay::Device::submit_prefix()
{
    end_occlusion();
    // A large visibility pass can leave several pages of reports on the
    // critical path at the end of the frame. Resolve the completed ranges
    // once while the CPU records later lists. Append to partial pages and
    // publish all results together after the normal segment fence.
    if (prefixes_submitted_ == 1 && samples_.end >= 64) {
        resolve_occlusion();
        resolve_timestamps();
    }
    auto &split_slot = gpu_split_slots_[prefixes_submitted_];
    if (gpu_timing_used_ && gpu_timing_used_ <= gpu_timing_slots - 2) {
        gpu_split_draws_[prefixes_submitted_] = prefix_draws_;
        split_slot = gpu_timing_used_;
        list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    }
    check(list_->Close(), "Close early NVN command list");
    ID3D12CommandList *lists[] = {list_.Get()};
    submit_uploads();
    queue_->ExecuteCommandLists(1, lists);
    if (!spread_prefixes_ && prefix_fence_ && prefix_limit_ == dense_submit_draws.size() &&
        prefixes_submitted_ + 1 < prefix_limit_) {
        check(queue_->Signal(prefix_fence_.Get(), ++prefix_mark_), "Signal early NVN submission");
        last_prefix_draw_ = prefix_draws_;
    }
    auto &spare_list = spare_lists_[prefixes_submitted_++];
    ++timing_.early_submits;

    // Keep both command lists and all their allocations live through the final fence.
    if (spare_list)
        check(spare_list->Reset(allocator_.Get(), nullptr), "Reset remaining NVN command list");
    else
        check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.Get(), nullptr,
                                         IID_PPV_ARGS(&spare_list)), "Create remaining NVN command list");
    list_.native().Swap(spare_list);
    bound_views_ = nullptr;
    if (split_slot)
        list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_++);
    decay_buffers();
}

void Replay::Device::decay_buffers()
{
    // A completed ExecuteCommandLists operation decays buffer states to COMMON.
    for (auto &buffer : buffers_) buffer.state = D3D12_RESOURCE_STATE_COMMON;
    for (auto &entry : shader_storage_) entry.second.state = D3D12_RESOURCE_STATE_COMMON;
    ++feedback_group_;
    visibility_result_.state = D3D12_RESOURCE_STATE_COMMON;
    feedback_predicate_.state = D3D12_RESOURCE_STATE_COMMON;
    feedback_tiles_.state = D3D12_RESOURCE_STATE_COMMON;
    predicate_.state = D3D12_RESOURCE_STATE_COMMON;
}

void Replay::Device::start_gpu_timing()
{
    gpu_split_slots_.fill(0);
    gpu_passes_.clear();
    gpu_draws_.clear();
    gpu_compute_samples_.clear();
    gpu_pass_open_ = false;
    if (!timing_.profile_gpu) return;
    if (!gpu_timing_queries_) {
        const D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, gpu_timing_slots, 0};
        check(device_->CreateQueryHeap(&desc, IID_PPV_ARGS(&gpu_timing_queries_)), "Create D3D12 timing queries");
        gpu_timing_readback_ = buffer(gpu_timing_slots * sizeof(UINT64), D3D12_HEAP_TYPE_READBACK,
                                      D3D12_RESOURCE_STATE_COPY_DEST);
        if (!timestamp_frequency_)
            check(queue_->GetTimestampFrequency(&timestamp_frequency_), "Query D3D12 timestamp frequency");
    }
    list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
    // Slot 1 ends the segment. The remaining slots are feedback-copy pairs.
    gpu_timing_used_ = 2;
}

void Replay::Device::start_gpu_pass(const ReplayState &state)
{
    if (!gpu_timing_used_ || gpu_timing_used_ > gpu_timing_slots - 2) return;
    const auto color = std::ranges::find_if(state.colors, [](const auto &attachment) { return attachment.serial != 0; });
    const auto &attachment = color == state.colors.end() ? state.depth : *color;
    const ColorTarget *target = nullptr;
    if (attachment.serial)
        target = color == state.colors.end() ? &depth_target(attachment.serial) : &targets_.at(attachment.serial);
    gpu_passes_.push_back({gpu_timing_used_, target ? target->width(attachment.level) : 0,
                           target ? target->height(attachment.level) : 0, target ? target->format : DXGI_FORMAT_UNKNOWN,
                           attachment.serial, timing_.draws});
    list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, gpu_timing_used_);
    gpu_timing_used_ += 2;
    gpu_pass_open_ = true;
}

void Replay::Device::end_gpu_pass()
{
    auto &pass = gpu_passes_.back();
    list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, pass.slot + 1);
    pass.draws = timing_.draws - pass.draws;
    gpu_pass_open_ = false;
}

void Replay::Device::read_gpu_timing(uint64_t frame)
{
    if (!gpu_timing_used_) return;
    const D3D12_RANGE range{0, gpu_timing_used_ * sizeof(UINT64)};
    void *mapped;
    check(gpu_timing_readback_->Map(0, &range, &mapped), "Read D3D12 timing queries");
    const auto *stamps = static_cast<const UINT64 *>(mapped);
    const auto elapsed = [&](UINT start) {
        return stamps[start + 1] >= stamps[start]
            ? 1000.0 * (stamps[start + 1] - stamps[start]) / timestamp_frequency_ : 0.0;
    };
    timing_.gpu_segment_ms += elapsed(0);
    auto pass = gpu_passes_.begin();
    auto draw = gpu_draws_.begin();
    auto compute = gpu_compute_samples_.begin();
    std::array<double, 3> compute_ms{};
    std::array<unsigned, 3> compute_count{};
    for (UINT i = 2; i < gpu_timing_used_; i += 2) {
        const auto split = std::ranges::find(gpu_split_slots_, i);
        if (split != gpu_split_slots_.end()) {
            if (gpu_pass_frame_ == frame) {
                const size_t index = split - gpu_split_slots_.begin();
                std::printf("[timing] Frame %llu GPU split %zu after %u draws: %.3f ms gap\n",
                            static_cast<unsigned long long>(frame), index + 1,
                            gpu_split_draws_[index], elapsed(i));
            }
            timing_.gpu_split_gap_ms += elapsed(i);
        } else if (pass != gpu_passes_.end() && i == pass->slot) {
            std::printf("[timing] Frame %llu GPU pass %zu: %.3f ms, %u draws, attachment #%llu %ux%u format %u\n",
                        static_cast<unsigned long long>(frame), size_t(pass - gpu_passes_.begin()) + 1,
                        elapsed(i), pass->draws, static_cast<unsigned long long>(pass->serial),
                        pass->width, pass->height, unsigned(pass->format));
            ++pass;
        } else if (draw != gpu_draws_.end() && i == draw->slot) {
            std::printf("[timing] GPU draw %u: %.4f ms, %s/%s depth %u mask %#x\n", draw->draw,
                        elapsed(i), draw->vertex.c_str(), draw->fragment.c_str(), draw->depth, draw->mask);
            ++draw;
        } else if (compute != gpu_compute_samples_.end() && i == compute->slot) {
            compute_ms[compute->kind] += elapsed(i);
            compute_count[compute->kind] += compute->count;
            ++compute;
        } else {
            timing_.gpu_feedback_ms += elapsed(i);
            ++timing_.gpu_feedback_timed;
        }
    }
    if (!gpu_compute_samples_.empty())
        std::printf("[timing] GPU compute totals: copy in %.3f ms/%u, copy out %.3f ms/%u, dispatch %.3f ms/%u\n",
                    compute_ms[0], compute_count[0], compute_ms[1], compute_count[1], compute_ms[2], compute_count[2]);
    const D3D12_RANGE no_write{};
    gpu_timing_readback_->Unmap(0, &no_write);
    gpu_timing_used_ = 0;
}

void Replay::Device::begin_segment()
{
    ++feedback_group_;
    visibility_result_.state = D3D12_RESOURCE_STATE_COMMON;
    feedback_predicate_.state = D3D12_RESOURCE_STATE_COMMON;
    feedback_tiles_.state = D3D12_RESOURCE_STATE_COMMON;
    predicate_.state = D3D12_RESOURCE_STATE_COMMON;
    // A readback can split one guest list into a large scene followed by
    // short passes. Predict from the same segment of the previous submit.
    previous_segment_draws_ = segment_index_ < segment_draws_.size() ? segment_draws_[segment_index_] : 0;
    prefix_limit_ = queue_submission_ ? early_submission_.count : 0;
    spread_prefixes_ = false;
    if (early_submission_.adaptive) {
        const auto min_third = previous_segment_draws_ >= 144 ? 48u : 96u;
        const auto third = std::clamp(previous_segment_draws_ / 3, min_third, 200u);
        if (prefix_limit_ == dense_submit_draws.size() && third == 200) {
            const auto *plan = select_submit_plan(submit_plans_, previous_segment_draws_, average_draws_[segment_index_]);
            prefix_thresholds_ = plan ? plan->draws : dense_submit_draws;
            if (plan && prefix_fence_ && spread_submissions(previous_segment_draws_,
                                                           average_draws_[segment_index_], plan->draws.back())) {
                spread_prefixes_ = true;
                prefix_thresholds_ = long_segment_draws(average_draws_[segment_index_]);
                if (timing_.trace_hitches && presented_frames_ % 120 == 0)
                    std::printf("[timing] Long segment submissions from draw %u to %u\n",
                                prefix_thresholds_.front(), prefix_thresholds_.back());
            }
            if (plan && timing_.trace_hitches && presented_frames_ % 120 == 0)
                std::printf("[timing] Frame %llu submission plan %u for %u average draws\n",
                            static_cast<unsigned long long>(presented_frames_ + 1), plan->minimum,
                            average_draws_[segment_index_]);
        } else if (prefix_limit_ == dense_submit_draws.size() && segment_index_ &&
                   post_readback_prefix(previous_segment_draws_)) {
            prefix_limit_ = 3;
            prefix_thresholds_ = {post_readback_prefix(previous_segment_draws_), third, third * 2};
        } else if (prefix_limit_ == 3 && third == 200) {
            prefix_thresholds_ = {100u, 240u, 400u};
        } else {
            prefix_limit_ = std::min(prefix_limit_, 2u);
            prefix_thresholds_ = {std::min(third, 160u), third * 2};
        }
    }
    const bool threaded = list_.enable(spread_prefixes_ && threaded_recording_);
    if (threaded && timing_.trace_hitches && presented_frames_ % 120 == 0)
        std::puts("[timing] Recording long segment on worker");
    timing_.pass_draws = 0;
    prefixes_submitted_ = 0;
    recovery_draw_ = recovery_splits_ = 0;
    dispatch_draw_ = dispatch_run_ = 0;
    dispatch_submitted_ = false;
    feedback_query_group_ = 0;
    tile_queries_.clear();
    prefix_draws_ = 0;
    last_prefix_draw_ = 0;
    segment_upload_start_ = timing_.upload;
    segment_started_ = timing_.now();
    ++timing_.submits;
    begin();
    segment_open_ = true;
    start_gpu_timing();
    timestamp_page_ = 0;
    pending_timestamp_reports_.clear();
    prior_feedback_.clear();
    pending_events_.clear();
    pending_samples_.clear();
    bound_programs_.clear();
    readable_ranges_.clear();
    if (cache_guest_pages_) readable_pages_.clear();
    null_cbv_ = {};
    srv_descriptors_.clear();
    ++sampled_binding_epoch_;
    uav_descriptors_.clear();
    raw_srv_descriptors_.clear();
    sampler_descriptors_.clear();
    scene_samplers_.clear();
    cpu_views_.used = cpu_samplers_.used = 0;
    pending_mesh_ = nullptr;
    pending_projection_ = nullptr;
    if (!projections_.empty())
        std::erase_if(projections_, [&](const auto &item) { return presented_frames_ - item.second.last >= 120; });
    // Only retire resources after the segment fence, never during a draw.
    if (!compact_meshes_.empty() && presented_frames_ % 120 == 0) {
        std::erase_if(compact_meshes_, [&](const auto &item) {
            if (presented_frames_ - item.second.reuse.last < 120) return false;
            mesh_bytes_ -= item.second.bytes;
            return true;
        });
    }
    vertex_uploads_.clear();
    ++input_segment_;
    if (retained_views_) retained_views_->begin(input_segment_);
    if (input_full_) {
        watched_inputs_.clear();
        input_page_.used = 0;
        input_full_ = false;
        // Replace a full page only after the previous segment fence. Keep
        // the existing allocation if the larger working set cannot fit.
        if (spread_prefixes_ && !tried_large_input_page_) {
            tried_large_input_page_ = true;
            MEMORYSTATUSEX memory{};
            memory.dwLength = sizeof(memory);
            if (GlobalMemoryStatusEx(&memory) && memory.ullAvailPhys >= (1024ull << 20)) {
                try {
                    input_page_ = make_input_page(large_input_capacity);
                    if (timing_.trace_hitches) std::puts("[timing] Expanded retained geometry to 96 MiB");
                } catch (const std::runtime_error &) {
                    if (FAILED(device_->GetDeviceRemovedReason())) throw;
                }
            }
        }
    }
    constant_uploads_.clear();
    support_uploads_.clear();
    for (auto &driver : driver_uploads_) driver.address = 0;
    packed_vertex_uploads_.clear();
    // Recycle only at the same completed segment boundary as ordinary uploads.
    if (packed_full_) {
        packed_streams_.clear();
        packed_page_.used = packed_shadow_bytes_ = 0;
        packed_full_ = false;
    }
    zero_vertex_input_ = 0;
    resolved_occlusion_ = 0;
    for (auto &page : timestamp_pages_) page.used = page.resolved = 0;
    for (auto &page : upload_pages_) page.used = 0;
    texture_page_used_ = 0;
    for (auto &[serial, target] : targets_) {
        target.touched = false;
        if (target.clear_on_submit) clear_recycled_color(target);
    }
    const auto texture_reset_started = timing_.profile_gpu ? timing_.now() : 0;
    for (auto &texture : textures_) {
        texture.second.uploaded = false;
        texture.second.linear_checked = false;
    }
    if (timing_.profile_gpu) {
        timing_.registered_textures += textures_.size();
        timing_.texture_reset += timing_.now() - texture_reset_started;
    }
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
}

void Replay::Device::finish_segment(uintptr_t defer_queue)
{
    if (tracing_frame())
        std::fprintf(stderr, "[nvn] Complete segment %zu after %u draws\n", segment_index_, prefix_draws_);
    if (segment_index_ < segment_draws_.size()) segment_draws_[segment_index_++] = prefix_draws_;
    end_occlusion();
    resolve_occlusion();
    if (gpu_pass_open_) end_gpu_pass();
    bool publishes_to_guest = !buffers_.empty() || !pending_timestamp_reports_.empty() || !pending_events_.empty();
    for (auto &target : targets_)
        if (target.second.touched && target.second.readback) {
            copy_color_to_readback(target.second);
            publishes_to_guest = true;
        }
    for (auto &buffer : buffers_) {
        transition(buffer, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_->CopyBufferRegion(buffer.readback.Get(), 0, buffer.gpu.Get(), 0, buffer.guest.size());
        timing_.guest_readback_bytes += buffer.guest.size();
        transition(buffer, D3D12_RESOURCE_STATE_COMMON);
    }
    // These buffers have independent destinations in the readback pages.
    // Order all shader writes before the copies in batches. The first copy
    // from a buffer last used in an earlier submission promotes it directly.
    std::array<D3D12_RESOURCE_BARRIER, 64> barriers;
    UINT count = 0;
    for (auto &[address, storage] : shader_storage_) {
        if (!storage.shader_modified || storage.state == D3D12_RESOURCE_STATE_COMMON ||
            storage.state == D3D12_RESOURCE_STATE_COPY_SOURCE) continue;
        auto &barrier = barriers[count++];
        barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {storage.gpu.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                              storage.state, D3D12_RESOURCE_STATE_COPY_SOURCE};
        if (count == barriers.size()) {
            list_->ResourceBarrier(count, barriers.data());
            count = 0;
        }
    }
    if (count) list_->ResourceBarrier(count, barriers.data());
    size_t read_page = 0, read_offset = 0;
    for (auto &[address, storage] : shader_storage_) {
        if (storage.shader_modified) {
            const size_t size = storage.guest.size();
            if (storage.readback) {
                list_->CopyBufferRegion(storage.readback.Get(), 0, storage.gpu.Get(), storage.prefix, size);
            } else {
                // Disjoint 4-byte aligned ranges. Reset the cursor only between
                // segments, after the preceding copies have been published.
                if (size > storage_page_size - read_offset) {
                    ++read_page;
                    read_offset = 0;
                }
                if (read_page == storage_pages_.size()) {
                    StorageReadback page;
                    page.resource = buffer(storage_page_size, D3D12_HEAP_TYPE_READBACK,
                                           D3D12_RESOURCE_STATE_COPY_DEST);
                    void *mapped = nullptr;
                    check(page.resource->Map(0, nullptr, &mapped), "Map shared storage readback");
                    page.mapped = static_cast<std::byte *>(mapped);
                    storage_pages_.push_back(std::move(page));
                    ++timing_.storage_readbacks;
                }
                auto &page = storage_pages_[read_page];
                storage.storage_readback = page.mapped + read_offset;
                list_->CopyBufferRegion(page.resource.Get(), read_offset, storage.gpu.Get(), storage.prefix, size);
                read_offset += size;
            }
            timing_.guest_readback_bytes += storage.guest.size();
            publishes_to_guest = true;
        }
        // No more commands access this storage before ExecuteCommandLists
        // completes. Buffers decay even after an explicit transition.
        storage.state = D3D12_RESOURCE_STATE_COMMON;
    }
    resolve_timestamps();
    if (publishes_to_guest) ++timing_.guest_readback_segments;
    timing_.guest_timestamp_reports += static_cast<unsigned>(pending_timestamp_reports_.size());
    if (gpu_timing_used_) {
        list_->EndQuery(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        list_->ResolveQueryData(gpu_timing_queries_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, gpu_timing_used_,
                               gpu_timing_readback_.Get(), 0);
    }
    list_.enable(false);
    const auto encoded = timing_.now();
    segment_open_ = false;
    timing_.encode += encoded - segment_started_;
    const bool defer = async_game_ && swap_ && defer_queue && buffers_.empty() && descriptors_.empty() &&
                       !samples_.end && pending_events_.empty();
    // Intermediate readbacks also end segments. Only the final one can
    // release callers waiting for replay to finish reading the commands.
    if (defer_queue && guest_access_.queue_recorded) guest_access_.queue_recorded();
    execute(true, false, defer);
    const auto completed = timing_.now();
    timing_.submit_wait += completed - encoded;
    if (defer) {
        ++timing_.async_game_submits;
        pending_game_queue_ = defer_queue;
        pending_game_frame_ = presented_frames_ + 1;
        return;
    }
    publish_segment(completed, presented_frames_ + 1);
}

Replay::FenceWait Replay::Device::wait_fence(uint64_t fence, uint64_t timeout_ns)
{
    if (!fence || fence != pending_game_fence_) return FenceWait::signaled;
    const auto started = timing_.now();
    const auto reached = fence_->GetCompletedValue();
    if (reached == UINT64_MAX) check(device_->GetDeviceRemovedReason(), "Complete NVN submission");
    const bool was_ready = reached >= fence;
    if (!was_ready) {
        if (!timeout_ns) return FenceWait::timeout;
        if (timeout_ns == UINT64_MAX) {
            check(fence_->SetEventOnCompletion(fence, nullptr), "Wait for deferred NVN submission");
        } else {
            if (!game_fence_event_) {
                game_fence_event_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
                if (!game_fence_event_) throw std::runtime_error("Cannot create deferred NVN fence event");
            }
            if (game_event_value_ != fence) {
                check(fence_->SetEventOnCompletion(fence, game_fence_event_.get()), "Set deferred NVN fence event");
                game_event_value_ = fence;
            }
            constexpr uint64_t ns_per_ms = 1000000;
            const auto milliseconds = timeout_ns / ns_per_ms + (timeout_ns % ns_per_ms != 0);
            const auto deadline = GetTickCount64() + milliseconds;
            while (fence_->GetCompletedValue() < fence) {
                const auto now = GetTickCount64();
                if (now >= deadline) return FenceWait::timeout;
                const auto result = WaitForSingleObject(game_fence_event_.get(),
                    static_cast<DWORD>(std::min<uint64_t>(deadline - now, INFINITE - 1)));
                if (result == WAIT_TIMEOUT && deadline - now < INFINITE) return FenceWait::timeout;
                if (result != WAIT_OBJECT_0 && result != WAIT_TIMEOUT)
                    throw std::runtime_error("Cannot wait for deferred NVN fence event");
            }
        }
    }
    check(device_->GetDeviceRemovedReason(), "Complete deferred NVN submission");
    const auto completed = timing_.now();
    if (!was_ready) {
        timing_.fence_wait += completed - started;
        timing_.submit_wait += completed - started;
    }
    pending_game_fence_ = 0;
    pending_game_queue_ = 0;
    publish_segment(completed, pending_game_frame_);
    if (pending_frame_stamp_) {
        timing_.frame(pending_game_frame_, pending_frame_stamp_);
        if (measure_display_) report_display();
        pending_frame_stamp_ = 0;
    }
    return was_ready ? FenceWait::signaled : FenceWait::waited;
}

void Replay::Device::publish_segment(int64_t completed, uint64_t frame)
{
    // Only the final fence covers every draw referencing this snapshot.
    constant_snapshot_busy_ = false;
    if (!overlap_pool_release_) release_unused_pools();
    finish_attachment_states(true);
    recycled_depth_serials_.clear();
    recycled_color_serials_.clear();
    const auto release_start = timing_.profile_gpu ? timing_.now() : 0;
    // The final segment fence covers both the private lists and their uploads.
    // Keep the command allocations and readback storage alive through the fence.
    if (timing_.profile_gpu) timing_.temporary_count += temporary_.size();
    if (retire_upload_minimum_ && temporary_.size() >= retire_upload_minimum_ && prefetch_worker_.joinable()) {
        const std::lock_guard lock(prefetch_lock_);
        if (!retiring_) {
            retired_commands_.swap(upload_commands_);
            retired_resources_.swap(temporary_);
            retiring_ = true;
            prefetch_ready_.notify_one();
        }
    }
    upload_commands_.clear();
    submitted_uploads_ = 0;
    temporary_.clear();
    if (timing_.profile_gpu) timing_.temporary_release += timing_.now() - release_start;
    // A later snapshot overwrites the entire resource, after all former readers finish.
    feedback_by_source_.clear();
    feedback_available_.swap(feedback_in_use_);
    descriptors_.clear();
    const auto texture_finish_started = timing_.profile_gpu ? timing_.now() : 0;
    for (auto &texture : textures_) texture.second.ready |= texture.second.uploaded;
    if (timing_.profile_gpu) timing_.texture_finish += timing_.now() - texture_finish_started;
    for (auto &[serial, target] : targets_) {
        target.activation_pending = target.clear_on_submit = false;
        target.ready |= target.touched;
    }
    const auto publish_started = timing_.profile_gpu ? timing_.now() : 0;
    for (auto &buffer : buffers_) {
        void *mapped;
        D3D12_RANGE read{0, buffer.guest.size()};
        check(buffer.readback->Map(0, &read, &mapped), "Map readback buffer");
        std::memcpy(buffer.guest.data(), mapped, buffer.guest.size());
        D3D12_RANGE no_write{};
        buffer.readback->Unmap(0, &no_write);
    }
    for (auto &[address, storage] : shader_storage_) {
        if (storage.shader_modified) {
            if (async_game_ && guest_access_.writable && !guest_access_.writable(address, storage.guest.size()))
                throw std::runtime_error("NVN shader storage destination was decommitted");
            std::memcpy(storage.guest.data(), storage.storage_readback, storage.guest.size());
        }
        const auto size = storage.storage_bytes();
        storage.guest = {};
        if (storage.mapped_upload) {
            if (try_mapped_storage_ && mapped_storage_.size() < max_idle_mapped_storage)
                mapped_storage_.push_back({std::move(storage.gpu), storage.mapped_upload});
        } else if (pool_storage_ && size <= storage_page_size) {
            if (small_storage_.size() < max_idle_storage)
                small_storage_.push_back(std::move(storage.gpu));
        } else {
            available_shader_storage_.emplace(size, std::move(storage));
        }
    }
    shader_storage_.clear();
    // Retain up to 1 MiB of mapped pages. A one-off spike need not persist.
    if (storage_pages_.size() > 16) storage_pages_.resize(16);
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
    // Use completed queries only to choose next frame's shader. Copies
    // still depend on the current query or fall back to a full refresh.
    for (auto [group, slot] : tile_queries_) {
        if (static_cast<const uint64_t *>(occlusion_pages_[slot / 64].mapped)[slot % 64]) continue;
        for (auto &writer : tile_writers_)
            if (writer.group == group) writer.hidden = true;
    }
    for (auto slot : visibility_samples_) {
        const auto count = static_cast<const uint64_t *>(occlusion_pages_[slot / 64].mapped)[slot % 64];
        hidden_draws_ = count ? 0 : std::min(2u, hidden_draws_ + 1);
    }
    visibility_samples_.clear();
    read_timestamps();
    samples_ = {0, 0, samples_passed(samples_)};
    for (const auto &event : pending_events_) {
        if (!guest_access_.writable(reinterpret_cast<uint64_t>(event.val), sizeof(uint32_t)))
            throw std::runtime_error("NVN event destination was decommitted");
        const std::atomic_ref word(*const_cast<uint32_t *>(event.val));
        if (event.mode == NVN_EVENT_SIGNAL_MODE_ADD) word.fetch_add(event.value, std::memory_order_release);
        else word.store(event.value, std::memory_order_release);
    }
    pending_events_.clear();
    if (timing_.profile_gpu) {
        const auto published = timing_.now();
        timing_.recycle += publish_started - completed;
        timing_.publish += published - publish_started;
        timing_.submit_finish += published - completed;
    }
    read_gpu_timing(frame);
}

void Replay::Device::submit(std::span<const std::span<const std::byte>> records, bool lower_left,
                            uintptr_t queue, size_t &list_index, bool near_minus_w)
{
    if (records.empty()) return;
    drain();
    if (timing_.profile_gpu) {
        timing_.guest_lists += static_cast<unsigned>(records.size());
        if (!timing_.submit_calls++) timing_.submit_entry = timing_.now();
    }
    ReplayState state = queue ? queues_[queue] : ReplayState{};
    predicated_ = false;
    counting_ = state.count_samples;
    samples_ = {0, 0, state.samples_passed};
    state.region.lower_left = lower_left;
    state.near_minus_w = near_minus_w;
    segment_draws_ = state.segment_draws;
    average_draws_ = state.average_draws;
    segment_index_ = 0;
    queue_submission_ = queue != 0;
    try {
        begin_segment();
        PipelineScan scan{records, queue};
        for (list_index = 0; list_index < records.size(); ++list_index)
            replay(records[list_index], state, scan_pipelines_ && pipeline_library_ ? &scan : nullptr);
        finish_segment(queue);
    } catch (...) {
        if (prefixes_submitted_ && SUCCEEDED(queue_->Signal(fence_.Get(), ++fence_value_)))
            fence_->SetEventOnCompletion(fence_value_, nullptr);
        // EndQuery and Close may still access the bound attachments.
        // Keep recycled targets alive until recording has finished.
        if (segment_open_) {
            end_occlusion();
            usable_ = SUCCEEDED(list_->Close());
        }
        if (hexagon_) hexagon_->cancel();
        finish_attachment_states(!segment_open_);
        for (auto serial : recycled_depth_serials_) release_depth(serial);
        recycled_depth_serials_.clear();
        for (auto serial : recycled_color_serials_) targets_.erase(serial);
        recycled_color_serials_.clear();
        if (prefixes_submitted_) usable_ = false;
        segment_open_ = false;
        gpu_timing_used_ = 0;
        upload_commands_.clear();
        submitted_uploads_ = 0;
        temporary_.clear();
        constant_snapshot_.Reset();
        constant_snapshot_busy_ = false;
        feedback_by_source_.clear();
        feedback_in_use_.clear();
        descriptors_.clear();
        shader_storage_.clear();
        physical_map_ = physical_flags_ = physical_writes_ = {};
        // An aborted upload may be retried with different guest bytes.
        snapshot_serial_ = 0;
#ifdef NVN_D3D12_FSR3
        if (temporal_upscaler_) temporal_upscaler_->reset_history();
#endif
        for (auto &[serial, texture] : textures_) {
            if (texture.uploaded && !texture.linear_shadow.empty()) {
                texture.ready = false;
                texture.linear_shadow.clear();
            }
        }
        throw;
    }
    state.segment_draws = segment_draws_;
    state.average_draws = average_draws_;
    state.count_samples = counting_;
    state.samples_passed = samples_.initial;
    if (queue) queues_[queue] = state;
    if (timing_.profile_gpu) timing_.submit_return = timing_.now();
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
    // Leave one back buffer available while a real/intermediate pair is queued.
    desc.BufferCount = lsfg_.enabled && !std::getenv("DM_LSFG_DOUBLE_BUFFER") ? 3 : 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap;
    check(factory_->CreateSwapChainForHwnd(queue_.Get(), hwnd, &desc, nullptr, nullptr, &swap),
          "Create DXGI swap chain");
    check(factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER), "Configure DXGI window");
    check(swap.As(&swap_), "Get DXGI swap chain interface");
    present_timer_.reset(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                               TIMER_MODIFY_STATE | SYNCHRONIZE));
    if (!present_timer_) present_timer_.reset(CreateWaitableTimerW(nullptr, FALSE, nullptr));
    if (!present_timer_) throw std::runtime_error("Create NVN presentation timer failed");
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    present_frequency_ = frequency.QuadPart;
    previous_present_ = 0;
    present_window_ = hwnd;
    present_monitor_ = nullptr;
    monitor_at_guest_rate_ = display_occluded_ = false;
    update_backbuffer_views();
}

void Replay::Device::update_backbuffer_views()
{
    const D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    DXGI_SWAP_CHAIN_DESC1 desc{};
    check(swap_->GetDesc1(&desc), "Get presentation buffer count");
    for (UINT i = 0; i < desc.BufferCount; ++i) {
        ComPtr<ID3D12Resource> image;
        check(swap_->GetBuffer(i, IID_PPV_ARGS(&image)), "Get DXGI render target");
        if (!backbuffer_rtvs_[i])
            check(device_->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&backbuffer_rtvs_[i])), "Create DXGI RTV heap");
        device_->CreateRenderTargetView(image.Get(), nullptr, backbuffer_rtvs_[i]->GetCPUDescriptorHandleForHeapStart());
    }
}

void Replay::Device::resize_present_output(DXGI_SWAP_CHAIN_DESC1 &desc)
{
    RECT client{};
    if (IsIconic(present_window_) || !GetClientRect(present_window_, &client) ||
        client.right <= 0 || client.bottom <= 0 ||
        client.right > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        client.bottom > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) return;
    const auto width = static_cast<UINT>(client.right);
    const auto height = static_cast<UINT>(client.bottom);
    if (desc.Width == width && desc.Height == height) return;
    drain();
    check(complete_present_copy(), "Complete presentation before resizing display output");
    present_copies_ = {};
    spatial_intermediate_ = {};
    lsfg_.chain.reset();
    check(swap_->ResizeBuffers(desc.BufferCount, width, height, desc.Format, desc.Flags), "Resize display output");
    desc.Width = width;
    desc.Height = height;
    update_backbuffer_views();
}

void Replay::Device::pack_hexagon(HexagonPipeline::Slot &slot, ColorTarget &source, const NVNcopyRegion &sr)
{
    // One texel per byte. Padding also satisfies the 128-lane HVX kernel.
    const UINT width = (UINT(sr.width) + 255) & ~255u, height = sr.height;
    const UINT bytes = width * height;
    auto &y = slot.luma;
    if (!y.gpu || y.gpu->GetDesc().Width != width || y.gpu->GetDesc().Height != height) {
        y = ColorTarget{};
        y.format = DXGI_FORMAT_R8_UNORM;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format = y.format;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, y.state, nullptr,
                                               IID_PPV_ARGS(&y.gpu)), "Create Hexagon input");
        const D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        check(device_->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&y.heap)), "Create Hexagon input RTV");
        device_->CreateRenderTargetView(y.gpu.Get(), nullptr, y.heap->GetCPUDescriptorHandleForHeapStart());
        y.readback = buffer(bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        slot.upload = buffer(bytes * 4, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        desc.Width *= 2;
        desc.Height *= 2;
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                                               IID_PPV_ARGS(&slot.output)), "Create Hexagon output");
    }

    const NVNcopyRegion padded{0, 0, 0, int(width), int(height), 1};
    blit_texture(source.gpu.Get(), source.state, y, sr, padded, false, false, false, false,
                 nullptr, false, SpatialPass::pack_luma);
    transition(y, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION texture{}, linear{};
    texture.pResource = y.gpu.Get();
    texture.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    linear.pResource = y.readback.Get();
    linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    linear.PlacedFootprint.Footprint = {y.format, width, height, 1, width};
    list_->CopyTextureRegion(&linear, 0, 0, 0, &texture, nullptr);
    transition(y, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

bool Replay::Device::hexagon_resolve(ColorTarget &source, const NVNcopyRegion &sr, bool scene)
{
    if (sr.width < 1 || sr.height < 1 || sr.width > 4096 || sr.height > 2160) return false;
    if (!hexagon_) hexagon_ = std::make_unique<HexagonPipeline>(fence_.Get());
    hexagon_->select(presented_frames_, sr, scene);
    if (hexagon_->recording) pack_hexagon(*hexagon_->recording, source, sr);
    auto *result = hexagon_->sample;
    if (!result) return false;
    if (result->uploaded) return true;

    const UINT width = (UINT(sr.width) + 255) & ~255u, height = sr.height;
    if (!hexagon_frames_++ || tracing_frame())
        std::fprintf(stderr, "[nvn] Hexagon v68 HVX SR %dx%d -> %dx%d, async detail age %llu, RPC %.2f ms\n",
                     sr.width, sr.height, sr.width * 2, sr.height * 2,
                     static_cast<unsigned long long>(presented_frames_ - result->frame), result->rpc_ms);
    D3D12_TEXTURE_COPY_LOCATION texture{}, linear{};
    texture.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    texture.pResource = result->output.Get();
    linear.pResource = result->upload.Get();
    linear.PlacedFootprint.Footprint = {DXGI_FORMAT_R8_UNORM, 2 * width, 2 * height, 1, 2 * width};
    transition(texture.pResource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyTextureRegion(&texture, 0, 0, 0, &linear, nullptr);
    transition(texture.pResource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    return true;
}

void Replay::Device::spatial_resolve(ColorTarget &source, ColorTarget &target, ColorTarget &intermediate,
                                     const NVNcopyRegion &sr, const NVNcopyRegion &dr, bool flip)
{
    const auto pass = use_hexagon_ && hexagon_resolve(source, sr, &intermediate == &scene_intermediate_)
        ? SpatialPass::compose : use_sgsr_ ? SpatialPass::sgsr : SpatialPass::easu;
    frame_info_ = {pass == SpatialPass::compose ? Upscaler::hexagon : use_sgsr_ ? Upscaler::sgsr : Upscaler::fsr1,
                   unsigned(sr.width), unsigned(sr.height)};
    if (!upscale_sharpening_) {
        blit_texture(source.gpu.Get(), source.state, target, sr, dr, true, flip, false, false,
                     nullptr, false, pass);
        return;
    }
    // Keep a scratch image only as large as the active rectangle. In the
    // scene path its lifetime is independent of swap-chain resizing.
    const auto size = intermediate.gpu ? intermediate.gpu->GetDesc() : D3D12_RESOURCE_DESC{};
    if (size.Width < UINT64(dr.width) || size.Height < UINT(dr.height)) {
        if (intermediate.gpu) temporary_.push_back(intermediate.gpu);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = dr.width;
        desc.Height = dr.height;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        // Spatial reconstruction writes nonnegative RGB and RCAS never reads alpha.
        desc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        ColorTarget next{};
        next.format = desc.Format;
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, next.state, nullptr,
                                               IID_PPV_ARGS(&next.gpu)), "Create FSR 1 intermediate");
        const D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        check(device_->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&next.heap)), "Create FSR 1 intermediate RTV");
        device_->CreateRenderTargetView(next.gpu.Get(), nullptr, next.heap->GetCPUDescriptorHandleForHeapStart());
        intermediate = std::move(next);
    }
    const NVNcopyRegion scratch{0, 0, 0, dr.width, dr.height, 1};
    blit_texture(source.gpu.Get(), source.state, intermediate, sr, scratch, true, flip, false, false,
                 nullptr, false, pass);
    blit_texture(intermediate.gpu.Get(), intermediate.state, target, scratch, dr, false, false, false, false,
                 nullptr, false, SpatialPass::rcas);
}

bool Replay::Device::use_dxgi_vsync(unsigned interval)
{
    if (!dxgi_vsync_ || interval != 1 || display_occluded_ ||
        !IsWindowVisible(present_window_) || IsIconic(present_window_))
        return false;
    const auto monitor = MonitorFromWindow(present_window_, MONITOR_DEFAULTTONULL);
    if (monitor != present_monitor_ || presented_frames_ % 120 == 0) {
        present_monitor_ = monitor;
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        // The guest's one-refresh interval is based on a 60 Hz clock.
        monitor_at_guest_rate_ = monitor && GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO *>(&info)) &&
            EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
            mode.dmDisplayFrequency == 60 && !(mode.dmDisplayFlags & DM_INTERLACED);
    }
    return monitor_at_guest_rate_;
}

void Replay::Device::pace_present(unsigned interval)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (interval && previous_present_) {
        const auto deadline = previous_present_ + present_frequency_ * interval / 60;
        const auto remaining = deadline - now.QuadPart;
        if (remaining > 0) {
            LARGE_INTEGER due;
            due.QuadPart = -std::max<int64_t>(1, remaining * 10000000 / present_frequency_);
            if (!SetWaitableTimer(present_timer_.get(), &due, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(present_timer_.get(), INFINITE) != WAIT_OBJECT_0)
                throw std::runtime_error("Wait for NVN presentation timer failed");
            // Keep timer wake-up latency from accumulating across frames.
            previous_present_ = deadline;
            return;
        }
    }
    previous_present_ = now.QuadPart;
}

void Replay::Device::measure_display()
{
    DXGI_FRAME_STATISTICS stats{};
    if (swap_->GetFrameStatistics(&stats) != S_OK) {
        ++display_errors_;
        previous_display_ = {};
    } else if (stats.PresentCount != previous_display_.PresentCount) {
        if (previous_display_.PresentCount) {
            const auto advance = stats.PresentCount - previous_display_.PresentCount;
            const auto refreshes = stats.PresentRefreshCount - previous_display_.PresentRefreshCount;
            ++display_samples_;
            display_refreshes_ += refreshes;
            // A jump in the present ID can include frames that went unobserved between polls.
            display_gaps_ += advance - 1;
            if (advance == 1 && refreshes > 1) display_repeats_ += refreshes - 1;
        }
        previous_display_ = stats;
    }
}

void Replay::Device::report_display()
{
    if (presented_frames_ % 120) return;
    std::printf("[timing] DXGI display at host frame %llu: %u observed frame changes over %u refreshes, "
                "%u extra refreshes between consecutive present IDs, %u unobserved present IDs, %u failed polls\n",
                static_cast<unsigned long long>(presented_frames_), display_samples_, display_refreshes_,
                display_repeats_, display_gaps_, display_errors_);
    std::fflush(stdout);
    display_samples_ = display_refreshes_ = display_repeats_ = display_gaps_ = display_errors_ = 0;
}

void Replay::Device::finish_present()
{
    if (!present_pending_) return;
    std::unique_lock lock(present_mutex_);
    present_cv_.wait(lock, [this] { return !present_requested_; });
    present_pending_ = false;
    if (repeat_signal_) pending_present_fence_ = std::exchange(repeat_signal_, 0);
    check(present_result_, "Present NVN target");
    display_occluded_ = present_result_ == DXGI_STATUS_OCCLUDED;
}

void Replay::Device::dispatch_present(ID3D12CommandList *copy)
{
    if (!present_worker_.joinable()) {
        present_worker_ = std::thread([this] {
            std::unique_lock lock(present_mutex_);
            for (;;) {
                present_cv_.wait(lock, [this] { return stop_present_ || present_requested_; });
                if (stop_present_) return;
                lock.unlock();
                HRESULT result = S_OK;
                if (repeat_copy_) {
                    queue_->ExecuteCommandLists(1, &repeat_copy_);
                    result = queue_->Signal(fence_.Get(), repeat_signal_);
                    if (FAILED(result)) repeat_signal_ = 0;
                }
                if (SUCCEEDED(result)) result = lsfg_.present(device_.Get(), queue_.Get(), swap_.Get(), present_window_, false);
                lock.lock();
                present_result_ = result;
                present_requested_ = false;
                present_cv_.notify_one();
            }
        });
        if (timing_.trace_hitches) std::puts("[timing] DXGI presentation worker started");
    }
    {
        const std::lock_guard lock(present_mutex_);
        repeat_copy_ = copy;
        if (copy) repeat_signal_ = ++fence_value_;
        present_requested_ = present_pending_ = true;
    }
    present_cv_.notify_one();
}

static constexpr NVNcopyRegion fit_display(int width, int height, int source_width, int source_height)
{
    NVNcopyRegion viewport{0, 0, 0, width, height, 1};
    if (int64_t(source_width) * height < int64_t(source_height) * width) {
        viewport.width = std::max<int64_t>(1, int64_t(source_width) * height / source_height);
        viewport.xoffset = (width - viewport.width) / 2;
    } else {
        viewport.height = std::max<int64_t>(1, int64_t(source_height) * width / source_width);
        viewport.yoffset = (height - viewport.height) / 2;
    }
    return viewport;
}

static_assert(fit_display(2560, 1080, 1280, 720).xoffset == 320);
static_assert(fit_display(1920, 1200, 1280, 720).yoffset == 60);
static_assert(fit_display(1920, 1080, 640, 480).width == 1440);
static_assert(fit_display(1280, 720, 1920, 1080).height == 720);

PresentInfo Replay::Device::present(uint64_t serial, unsigned interval, bool lower_left, PresentCrop crop)
{
    finish_present();
    if (pending_frame_stamp_ || tracing_frame()) drain();
    const auto started = timing_.now();
    if (timing_.profile_gpu && interval <= 1) ++timing_.single_vsync_presents;
    if (timing_.profile_gpu) {
        if (timing_.submit_calls == 1 && last_present_end_ &&
            timing_.submit_entry >= last_present_end_ && timing_.submit_return <= started) {
            timing_.before_submit += timing_.submit_entry - last_present_end_;
            timing_.after_submit += started - timing_.submit_return;
            ++timing_.submit_phase_samples;
        }
        timing_.submit_calls = 0;
    }
    if (!swap_) throw std::runtime_error("No D3D12 presentation window");
    auto &target = targets_.at(serial);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    check(swap_->GetDesc1(&desc), "Get DXGI swap chain size");
    // DXGI stretches the whole swap chain to the client. Fit the guest
    // crop inside a client-sized buffer before that stretch can occur.
    const bool fit_client = borderless_ || spatial_upscale_;
    if (fit_client) resize_present_output(desc);
    const auto &frame = target.footprint.Footprint;
    const bool resized = desc.Width != frame.Width || desc.Height != frame.Height;
    if ((!target.ready && !(pending_game_fence_ && target.touched)) ||
        (resized && !fit_client))
        throw std::runtime_error("Incompatible NVN presentation target");
    const NVNcopyRegion region{0, 0, 0, static_cast<int>(desc.Width), static_cast<int>(desc.Height), 1};
    const auto frame_width = static_cast<int>(frame.Width);
    const auto frame_height = static_cast<int>(frame.Height);
    if (!crop.width && !crop.height) crop = {0, 0, frame_width, frame_height};
    if (crop.x < 0 || crop.y < 0 || crop.width <= 0 || crop.height <= 0 ||
        crop.width > frame_width - crop.x || crop.height > frame_height - crop.y)
        throw std::runtime_error("NVN window crop outside presentation target");
    const bool cropped = crop.width != frame_width || crop.height != frame_height;
    const auto viewport = fit_display(region.width, region.height, crop.width, crop.height);
    if (tracing_frame()) {
        DXGI_SWAP_CHAIN_DESC swap_desc{};
        check(swap_->GetDesc(&swap_desc), "Inspect DXGI presentation window");
        std::fprintf(stderr, "[nvn] Present #%llu window visible %d interval %u crop %d,%d %dx%d\n",
                     static_cast<unsigned long long>(serial), IsWindowVisible(swap_desc.OutputWindow),
                     interval, crop.x, crop.y, crop.width, crop.height);
    }
    const NVNcopyRegion source{crop.x, crop.y, 0, crop.width, crop.height, 1};
    ComPtr<ID3D12Resource> back;
    const auto index = swap_->GetCurrentBackBufferIndex();
    check(swap_->GetBuffer(index, IID_PPV_ARGS(&back)),
          "Get DXGI back buffer");
    const auto last_outputs = lsfg_.outputs;
    const bool frame_generation = lsfg_.enabled;
    const bool dxgi_pacing = !frame_generation && use_dxgi_vsync(interval);
    // DXGI can synchronously send messages to the window owner.
    const bool worker = overlap_present_ && !dxgi_pacing && !measure_display_ && !display_occluded_ &&
        GetWindowThreadProcessId(present_window_, nullptr) != GetCurrentThreadId();
    PresentCopy *available = nullptr;
    ID3D12CommandList *repeat = nullptr;
    if (worker && !cropped && !resized && !tracing_frame() && !trace_dred_ && !query_open_ &&
        submitted_uploads_ == upload_commands_.size()) {
        for (auto &entry : present_copies_) {
            if (!entry.commands) {
                available = &entry;
                break;
            }
            if (entry.source.Get() == target.gpu.Get() && entry.back.Get() == back.Get() &&
                entry.before == target.state && entry.lower_left == lower_left) {
                repeat = entry.commands.Get();
                break;
            }
        }
    }
    if (!repeat) begin(true);
    std::vector<std::tuple<uint64_t, ColorTarget *, ComPtr<ID3D12Resource>, uint64_t, uint64_t>> traced_images;
    if (tracing_frame()) {
        for (auto &[key, image] : targets_) {
            if (!image.touched || image.width(0) < 640 || image.gpu->GetDesc().DepthOrArraySize != 1 || image.readback)
                continue;
            const auto layout = image.gpu->GetDesc();
            uint64_t row_bytes, total;
            device_->GetCopyableFootprints(&layout, 0, 1, 0, nullptr, nullptr, &row_bytes, &total);
            image.readback = buffer(total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
            copy_color_to_readback(image);
            traced_images.emplace_back(key, &image, std::move(image.readback), row_bytes, total);
        }
    }
    if (repeat) {
        // The same direct list cannot execute again until the previous
        // copy has completed, even if Present has already returned.
        check(complete_present_copy(), "Complete previous presentation copy");
        ++timing_.deferred_presents;
        if (timing_.trace_hitches && (presented_frames_ < 12 || presented_frames_ % 120 == 0))
            std::printf("[timing] Reused presentation copy for buffer %u\n", index);
    } else if (lower_left || cropped || resized) {
        ColorTarget screen{};
        screen.gpu = back;
        screen.heap = backbuffer_rtvs_[index];
        transition(back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (viewport.width != region.width || viewport.height != region.height) {
            const float black[]{0, 0, 0, 1};
            list_->ClearRenderTargetView(screen.heap->GetCPUDescriptorHandleForHeapStart(), black, 0, nullptr);
        }
        const bool use_fsr = spatial_upscale_ && spatial_frame_ != presented_frames_ &&
                             viewport.width >= crop.width && viewport.height >= crop.height &&
                             (viewport.width > crop.width || viewport.height > crop.height);
        if (use_fsr) {
            spatial_resolve(target, screen, spatial_intermediate_, source, viewport, lower_left);
        } else {
            blit_texture(target.gpu.Get(), target.state, screen, source, viewport, cropped || resized,
                         lower_left, false, false);
        }
        transition(back.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    } else {
        const auto before = target.state;
        transition(target, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyResource(back.Get(), target.gpu.Get());
        transition(back.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
        transition(target, before);
    }
    const bool defer = defer_present_copy_ && traced_images.empty();
    if (defer) {
        // DXGI uses the same queue. Keep both resources and the recorded
        // descriptors live until the allocator can be reset in begin().
        pending_present_range_ = target.placement;
        pending_present_source_ = target.gpu;
        pending_present_backbuffer_ = back;
    }
    if (!repeat) execute(false, defer);
    if (available) {
        available->placement = target.placement;
        available->source = target.gpu;
        available->back = back;
        available->before = target.state;
        available->lower_left = lower_left;
        available->commands.Swap(list_.native());
        available->allocator.Swap(allocator_);
        available->pages.swap(descriptor_pages_);
        // Restore the game context. begin(true) creates a fresh presentation
        // context on the next miss, without resetting this list's allocator.
        allocator_.Swap(alternate_allocator_);
        list_.native().Swap(alternate_list_);
        descriptor_pages_.swap(alternate_pages_);
        recording_present_ = false;
    }
    for (const auto &[key, image, readback, row_bytes, total] : traced_images) {
        const auto &layout = image->footprint.Footprint;
        const D3D12_RANGE read{0, static_cast<SIZE_T>(total)};
        void *pixels;
        check(readback->Map(0, &read, &pixels), "Read traced NVN color target");
        const auto data = static_cast<const uint8_t *>(pixels);
        size_t nonzero = 0;
        for (size_t y = 0; y < layout.Height; ++y)
            for (size_t x = 0; x < row_bytes; ++x) nonzero += data[y * layout.RowPitch + x] != 0;
        const D3D12_RANGE written{};
        readback->Unmap(0, &written);
        std::fprintf(stderr, "[nvn] Color #%llu readback format %u has %zu nonzero bytes\n",
                     static_cast<unsigned long long>(key), unsigned(image->format), nonzero);
    }
    descriptors_.clear();
    const auto graphics_end = timing_.now();
    // Keep software pacing for guest intervals that the display cannot supply.
    pace_present(dxgi_pacing ? 0 : interval);
    lsfg_.guest_interval = interval;
    const auto present_start = timing_.now();
    if (worker && defer) {
        dispatch_present(repeat);
    } else {
        const auto status = lsfg_.present(device_.Get(), queue_.Get(), swap_.Get(), present_window_, dxgi_pacing);
        check(status, "Present NVN target");
        display_occluded_ = status == DXGI_STATUS_OCCLUDED;
    }
    timing_.dxgi_vsync_presents += dxgi_pacing;
    if (measure_binding_cost_ && timing_.active && presented_frames_ % 16 == 0)
        ++timing_.binding_sample_frames;
    if (measure_input_cost_ && timing_.active && presented_frames_ % 16 == 0)
        ++timing_.input_sample_frames;
    ++presented_frames_;
    previous_tile_writers_.swap(tile_writers_);
    tile_writers_.clear();
    if (timing_.trace_hitches && prefix_fence_ && presented_frames_ % 120 == 0) {
        std::printf("[timing] GPU progress advanced %u submissions\n", advanced_prefixes_);
        advanced_prefixes_ = 0;
    }
    if (pipeline_library_) {
        pipeline_library_->checkpoint();
        pipeline_library_->advance([this](const GraphicsPipelineCache::Recipe *recipe) { warm_next_recipe(recipe); });
    }
    if (texture_usage_) {
        texture_usage_->checkpoint();
        if (block_usage_) block_usage_->checkpoint();
        if (refill_pending_.exchange(false)) {
            try {
                refill_prefetch();
            } catch (const std::bad_alloc &) {
                // A deferred snapshot can still take the ordinary draw path.
            }
        }
    }
    timing_.present_wait += graphics_end - started;
    timing_.pace += present_start - graphics_end;
    timing_.dxgi += timing_.now() - present_start;
    if (measure_display_) measure_display();
    if (timing_.active || timing_.interval_only || measure_display_) {
        const auto stamp = FrameTiming::frame_stamp();
        if (pending_game_fence_) pending_frame_stamp_ = stamp;
        else {
            timing_.frame(presented_frames_, stamp);
            if (measure_display_) report_display();
        }
    }
    if (timing_.profile_gpu) last_present_end_ = timing_.now();

    // Sample only this present. A menu may immediately follow a scaled scene.
    auto info = frame_info_;
    info.lsfg = frame_generation;
    info.hvx_fg = frame_generation && hvx_fg_;
    info.outputs = last_outputs;
    frame_info_ = {};
    if (!info.render_width) {
        info.render_width = crop.width;
        info.render_height = crop.height;
    }
    info.output_width = viewport.width;
    info.output_height = viewport.height;
    return info;
}

std::vector<std::byte> Replay::Device::read_color_target(uint64_t serial)
{
    drain();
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

void Replay::flush_cpu_texture(uint64_t serial)
{
    device_->drain();
    device_->flush_cpu_texture(serial);
}
void Replay::remove_color_target(uint64_t serial)
{
    device_->drain();
    device_->remove_color_target(serial);
}
bool Replay::has_color_target(uint64_t serial) const { return device_->has_color_target(serial); }
void Replay::add_buffer(std::span<std::byte> memory) { device_->add_buffer(memory); }
void Replay::add_compute_program(const void *program, std::span<const std::byte> dxil)
{
    device_->add_compute_program(program, dxil);
}
void Replay::add_color_target(uint64_t serial, uint32_t width, uint32_t height,
                              std::span<std::byte> rgba)
{
    device_->drain();
    device_->add_color_target(serial, width, height, rgba);
}
void Replay::prefetch_texture(const void *texture)
{
    device_->prefetch_texture(*static_cast<const tex_t *>(texture));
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
    device_->submit(std::span(&records, 1), lower_left, queue, list_index, false);
}

void Replay::submit_batch(std::span<const std::span<const std::byte>> records, bool lower_left,
                          uintptr_t queue, size_t &list_index, bool near_minus_w)
{
    device_->submit(records, lower_left, queue, list_index, near_minus_w);
}

void Replay::forget_queue(uintptr_t queue) { device_->forget_queue(queue); }

void Replay::set_guest_access(GuestAccess access) { device_->set_guest_access(access); }

void Replay::add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment, GraphicsShader compute)
{
    device_->drain();
    device_->add_guest_graphics(serial, vertex, fragment, compute);
}

void Replay::remove_guest_graphics(uint64_t serial)
{
    device_->drain();
    device_->remove_guest_graphics(serial);
}
uint64_t Replay::pending_fence(uintptr_t queue) const { return device_->pending_fence(queue); }
Replay::FenceWait Replay::wait_fence(uint64_t fence, uint64_t timeout_ns)
{
    return device_->wait_fence(fence, timeout_ns);
}
void Replay::drain() { device_->drain(); }
void Replay::attach_window(void *hwnd, uint32_t width, uint32_t height)
{
    device_->attach_window(static_cast<HWND>(hwnd), width, height);
}
void Replay::detach_window() { device_->detach_window(); }

const char *Replay::fsr3_unavailable() const noexcept { return device_->fsr3_unavailable(); }
PresentInfo Replay::present(uint64_t color_serial, unsigned interval, bool lower_left, PresentCrop crop)
{
    return device_->present(color_serial, interval, lower_left, crop);
}

std::vector<std::byte> Replay::read_color_target(uint64_t serial) { return device_->read_color_target(serial); }

} // namespace nvn_d3d12
