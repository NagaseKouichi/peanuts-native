// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-FileCopyrightText: Copyright 2025 lsfg-vk
// SPDX-License-Identifier: GPL-3.0-or-later
// D3D12 adaptation of vk_android/lsfg/lsfg_chain.c. See that directory for attribution.
#include "lsfg.h"
extern "C" {
#include "../vk_android/lsfg/lsfg.h"
}
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

#include "hexagon/flow_worker.h"
#include "hvx_luma_dxil.h"
#include "hvx_warp_dxil.h"

namespace windows_lsfg {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

static void require(HRESULT hr) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "[RED] LSFG D3D12 error %08lx\n", (unsigned long)hr);
        throw std::runtime_error("D3D12 operation failed");
    }
}
static int option(const char *name, int fallback) {
    auto s = std::getenv(name);
    return s ? std::atoi(s) : fallback;
}
static int refresh(HWND window) {
    MONITORINFOEXW m{};
    m.cbSize = sizeof m;
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m) &&
        EnumDisplaySettingsW(m.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
        return int(mode.dmDisplayFrequency);
    return 60;
}

static constexpr UINT output_interval(int hz, float seconds, unsigned generated, unsigned guest_interval) {
    if (!generated) return 0;
    // The measured period includes our own display wait. Rounding up near a
    // whole refresh can sustain that wait after a slow scene ends. Keep the
    // rounding allowance only for intervals requested by the guest (60 Hz).
    const float budget = hz * seconds / (generated + 1);
    const float requested = hz * (guest_interval / 60.f) / (generated + 1);
    const auto ticks = std::max(std::min(budget,requested) + .05f, budget - .05f);
    return std::clamp(UINT(ticks),1u,4u);
}

static_assert(output_interval(120,1.f/30,1,1) == 1);
static_assert(output_interval(120,1.f/30,1,2) == 2);
static_assert(output_interval(120,1.f/24,1,1) == 2);
static_assert(output_interval(60,1.f/60,1,1) == 1);
static_assert(output_interval(120,1.f/30,0,2) == 0);

struct Image {
    ComPtr<ID3D12Resource> resource;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    UINT w = 0, h = 0;
    void transition(ID3D12GraphicsCommandList *cmd, D3D12_RESOURCE_STATES next) {
        if (state == next) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {resource.Get(), 0, state, next};
        cmd->ResourceBarrier(1, &b);
        state = next;
    }
};
struct Level {
    Image *mip, *a, *b, *history[3][2], *t[3], *u[2], *motion, *delta1, *delta2;
};
struct Kernel {
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    bool constants = false;
};
struct Slot {
    UINT stamps = 0, phases[12]{};
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    UINT64 pending = 0;
};
struct Chain {
    ID3D12Device *device;
    ID3D12CommandQueue *queue;
    ComPtr<ID3D12Fence> fence;
    Slot slots[8];
    UINT64 serial = 0;
    ID3D12GraphicsCommandList *cmd = nullptr;
    bool strict = option("DM_LSFG_GLOBAL_BARRIERS",0) != 0;
    ComPtr<ID3D12QueryHeap> queries;
    ComPtr<ID3D12Resource> readback;
    UINT64 frequency = 0;
    double phase[6]{};
    unsigned samples = 0, synthesis = 0;
    void stamp(UINT stage) {
        if (!queries) return;
        auto &s = slots[serial%8];
        s.phases[s.stamps] = stage;
        cmd->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,UINT(serial%8)*12+s.stamps++);
    }
    void collect(Slot &s) {
        if (!s.stamps) return;
        UINT64 *data = nullptr;
        auto offset = (serial%8)*12;
        D3D12_RANGE range{offset*8,(offset+s.stamps)*8};
        require(readback->Map(0,&range,reinterpret_cast<void**>(&data)));
        for (UINT i=1;i<s.stamps;++i) {
            auto stage = s.phases[i];
            phase[stage] += double(data[offset+i]-data[offset+i-1])*1000./frequency;
            samples += stage==1;
            synthesis += stage==4;
        }
        D3D12_RANGE none{};
        readback->Unmap(0,&none);
        s.stamps = 0;
        if (samples>=120) {
            std::printf("[fg-gpu] real=%u generated=%u capture=%.3f shared=%.3f flow=%.3f synth=%.3f output=%.3f ms/real\n",
                        samples,synthesis,phase[1]/samples,phase[2]/samples,phase[3]/samples,
                        phase[4]/samples,phase[5]/samples);
            for (auto &v : phase) v=0;
            synthesis=samples=0;
        }
    }
    std::deque<Image> images;
    Level levels[7]{};
    Image *beta[4], *flow[6], *frames[2], *generated[3];
    Kernel kernels[303];
    std::unique_ptr<FlowWorker> hvx;
    Image *history[3]{}, *luma=nullptr, *vectors=nullptr;
    ComPtr<ID3D12DescriptorHeap> heap;
    // The input pair and three history indices recur every six frames.
    // 34 shared passes + at most 3 * 66 generation passes.
    static constexpr UINT passes = 232, stride = 10;
    bool bound[6 * passes]{};
    UINT table = 0, step = 0;
    unsigned count = 0, total = 0, flips = 0;
    float scale;
    int multiplier = std::clamp(option("DM_LSFG_MULT", 2), 2, 4);
    bool dynamic = option("DM_LSFG_DYNAMIC", 1) != 0;
    int target, refresh_rate;
    lsfg_pacer pacer{};
    double credit = 0;
    Clock::time_point sampled = Clock::now();
    static constexpr auto motion = DXGI_FORMAT_R16G16B16A16_FLOAT;
    Image *make(UINT w, UINT h, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM) {
        auto &i = images.emplace_back();
        i.w = std::max(1u, w);
        i.h = std::max(1u, h);
        D3D12_HEAP_PROPERTIES props{};
        props.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = i.w;
        desc.Height = i.h;
        desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format = format;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        require(device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &desc, i.state,
                                                nullptr, IID_PPV_ARGS(&i.resource)));
        return &i;
    }
    Chain(ID3D12Device *d, ID3D12CommandQueue *q, const DXGI_SWAP_CHAIN_DESC1 &desc, HWND window)
        : device(d), queue(q) {
        UINT w = desc.Width, h = desc.Height;
        int hz = refresh(window);
        refresh_rate = hz;
        target = option("DM_LSFG_TARGET", 0);
        if (target <= 0 || target > hz) target = hz;
        int percent = option("DM_LSFG_FLOW", 0);
        scale = (percent ? std::clamp(percent, 25, 100) : (w > 1280 ? 25 : 50)) * 0.01f;
        require(d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        if (option("DM_LSFG_PROFILE",0)) {
            require(q->GetTimestampFrequency(&frequency));
            D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,96,0};
            require(d->CreateQueryHeap(&qd,IID_PPV_ARGS(&queries)));
            D3D12_HEAP_PROPERTIES props{};
            props.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width=96*8;
            rd.Height=rd.DepthOrArraySize=rd.MipLevels=rd.SampleDesc.Count=1;
            rd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            require(d->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_COPY_DEST,
                                                nullptr,IID_PPV_ARGS(&readback)));
        }
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.NumDescriptors = 6 * passes * stride;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        require(d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));
        step = d->GetDescriptorHandleIncrementSize(hd.Type);
        // Generated frames are consumed before the next dispatch on this queue.
        generated[0]=make(w,h);
        for (int j=1;j<multiplier-1;++j) generated[j]=generated[0];
        if (option("DM_LSFG_HVX",0)) {
            for (auto &i : history) i=make(w,h);
            luma=make(256,144,DXGI_FORMAT_R8_UNORM);
            vectors=make(64,18);
            kernel(1,1,1);
            kernel(2,3,1);
            hvx=std::make_unique<FlowWorker>(device,fence.Get());
            std::printf("[hvx-fg] %ux%u bidirectional 256x144, target=%d\n",w,h,target);
            sampled=Clock::now();
            return;
        }
        for (auto &i : frames) i = make(w,h);
        w = UINT(w*scale);
        h = UINT(h*scale);
        for (int l = 0; l < 7; ++l) {
            auto &p = levels[l];
            p.mip = make(w>>l, h>>l, DXGI_FORMAT_R8_UNORM);
            UINT x = (p.mip->w+1)/2, y = (p.mip->h+1)/2;
            p.a = make(x,y);
            p.b = make(x,y);
            x = (x+1)/2;
            y = (y+1)/2;
            for (auto &pair : p.history) for (auto &i : pair) i = make(x,y);
            for (auto &i : p.t) i = make(x,y);
            for (auto &i : p.u) i = make(x,y);
            p.motion = make(x,y,motion);
            if (l < 3) {
                p.delta1 = make(x,y,motion);
                p.delta2 = make(x,y,motion);
            }
            if (!l) {
                for (auto &i : beta) i = make(x,y);
                for (int j=0; j<6; ++j) flow[j] = make(x>>j,y>>j,DXGI_FORMAT_R8_UNORM);
            }
        }
        // Walk the graph before starting the pacer. Pipeline creation during
        // the first probe would otherwise count against the measured base rate.
        shared();
        generate(0,.5f);
        sampled = Clock::now();
        std::printf("[lsfg] %ux%u flow=%ux%u multiplier=%d target=%d dynamic=%d refresh=%d\n",
                    desc.Width, desc.Height, w, h, multiplier, target, dynamic, hz);
    }
    ~Chain() {
        if (serial) fence->SetEventOnCompletion(serial, nullptr);
    }
    void begin() {
        auto &s = slots[serial % 8];
        if (!s.list) {
            require(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.allocator)));
            require(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.allocator.Get(), nullptr,
                                               IID_PPV_ARGS(&s.list)));
        } else {
            if (fence->GetCompletedValue() < s.pending) require(fence->SetEventOnCompletion(s.pending, nullptr));
            collect(s);
            require(s.allocator->Reset());
            require(s.list->Reset(s.allocator.Get(), nullptr));
        }
        cmd = s.list.Get();
        auto views = heap.Get();
        cmd->SetDescriptorHeaps(1, &views);
        stamp(0);
    }
    void submit() {
        auto &s = slots[serial%8];
        if (s.stamps) cmd->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,
                UINT(serial%8)*12,s.stamps,readback.Get(),(serial%8)*96);
        require(cmd->Close());
        ID3D12CommandList *lists[] = {cmd};
        queue->ExecuteCommandLists(1, lists);
        require(queue->Signal(fence.Get(), serial+1));
        slots[serial % 8].pending = serial+1;
        ++serial;
    }
    Kernel &kernel(UINT id, UINT inputs, UINT outputs) {
        auto &k = kernels[id];
        if (k.pipeline) return k;
        k.constants = id<=2 || id==255 || id==256 || id==280 || id==281 || id==285 || id==289 || id==297 || id==302;
        UINT samplers = k.constants && id!=255 && id!=302 ? 2 : 1;
        UINT base = samplers + k.constants;
        D3D12_DESCRIPTOR_RANGE ranges[] = {
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, inputs, base, 0, 0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, outputs, base+inputs, 0, inputs}
        };
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].DescriptorTable = {2, ranges};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {0,0,12};
        D3D12_STATIC_SAMPLER_DESC ss[2]{};
        for (UINT i=0; i<samplers; ++i) {
            auto &s = ss[i];
            s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            s.AddressU = s.AddressV = s.AddressW = i ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_BORDER;
            s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            s.MaxAnisotropy = 1;
            s.MaxLOD = D3D12_FLOAT32_MAX;
            s.ShaderRegister = i + k.constants;
            if (id==280 || id==281 || id==298) s.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
        }
        D3D12_ROOT_SIGNATURE_DESC rd{1u+k.constants,params,samplers,ss,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob;
        require(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
        require(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&k.root)));
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = k.root.Get();
        if (id<=2) {
            pd.CS = id==1 ? D3D12_SHADER_BYTECODE{hvx_luma_dxil,sizeof(hvx_luma_dxil)}
                          : D3D12_SHADER_BYTECODE{hvx_warp_dxil,sizeof(hvx_warp_dxil)};
            require(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&k.pipeline)));
            return k;
        }
        std::ifstream in(std::filesystem::path(_wgetenv(L"DM_LSFG_PATH")) / (std::to_string(id)+".dxil"),
                         std::ios::binary | std::ios::ate);
        if (!in || in.tellg() <= 0 || in.tellg() > 16*1024*1024) throw std::runtime_error("Invalid LSFG shader");
        std::vector<char> data(static_cast<size_t>(in.tellg()));
        if (!in.seekg(0).read(data.data(),data.size())) throw std::runtime_error("Incomplete LSFG shader");
        pd.CS = {data.data(),data.size()};
        require(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&k.pipeline)));
        return k;
    }
    using Views = std::initializer_list<Image*>;
    void run(UINT id, Views src, Views dst, float timestamp=0, UINT first=0, UINT fine=0, UINT group=8) {
        auto &k = kernel(id,UINT(src.size()),UINT(dst.size()));
        if (!cmd) return;
        auto cpu = heap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = heap->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += table*stride*step;
        gpu.ptr += table*stride*step;
        for (auto *i : src) {
            if (i) i->transition(cmd,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (!bound[table]) {
                D3D12_SHADER_RESOURCE_VIEW_DESC nullView{};
                nullView.Format = motion;
                nullView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                nullView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                nullView.Texture2D.MipLevels = 1;
                device->CreateShaderResourceView(i ? i->resource.Get() : nullptr, i ? nullptr : &nullView, cpu);
            }
            cpu.ptr += step;
        }
        for (auto *i : dst) {
            i->transition(cmd,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if (!bound[table]) device->CreateUnorderedAccessView(i->resource.Get(), nullptr, nullptr, cpu);
            cpu.ptr += step;
        }
        bound[table++] = true;
        cmd->SetComputeRootSignature(k.root.Get());
        cmd->SetPipelineState(k.pipeline.Get());
        cmd->SetComputeRootDescriptorTable(0,gpu);
        if (k.constants) {
            struct { UINT offset[2], first, fine, color, hdr; float inverse, time, threshold; UINT pad[3]; }
                constants{{},first,fine,0,0,1.f/scale,timestamp,.5f,{}};
            if (id==2) {
                // Avoid a per-pixel UAV dimension query on the Adreno path.
                const auto *out=*dst.begin();
                struct { UINT width,height,pad[2]; float dx,dy,reserved,t; }
                    warp{out->w,out->h,{},1.f/out->w,1.f/out->h,0,timestamp};
                cmd->SetComputeRoot32BitConstants(1,8,&warp,0);
            } else cmd->SetComputeRoot32BitConstants(1,12,&constants,0);
        }
        auto *out = *dst.begin();
        if (id==2) group=16;
        cmd->Dispatch((out->w+group-1)/group,(out->h+group-1)/group,1);
        // Every dependent read transitions UAV to SRV, ordering the write.
        // Keep the old global barrier for A/B timing on the same driver.
        if (strict) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            cmd->ResourceBarrier(1,&barrier);
        }
    }
    void shared() {
        table = (count%6)*passes;
        auto &m = levels;
        run(255,{frames[count%2]}, {m[0].mip,m[1].mip,m[2].mip,m[3].mip,m[4].mip,m[5].mip,m[6].mip},0,0,0,64);
        unsigned h = count%3;
        for (auto &p : levels) {
            run(290,{p.mip},{p.a});
            run(291,{p.a},{p.b});
            run(292,{p.b},{p.t[0],p.t[1]});
            run(293,{p.t[0],p.t[1]},{p.history[h][0],p.history[h][1]});
        }
        auto &a = levels[0].history;
        auto &b = beta;
        run(298,{a[(h+1)%3][0],a[(h+1)%3][1],a[(h+2)%3][0],a[(h+2)%3][1],a[h][0],a[h][1]},{b[0],b[1]});
        run(299,{b[0],b[1]},{b[2],b[3]});
        run(300,{b[2],b[3]},{b[0],b[1]});
        run(301,{b[0],b[1]},{b[2],b[3]});
        run(302,{b[2],b[3]},{flow[0],flow[1],flow[2],flow[3],flow[4],flow[5]},.5f,0,0,32);
    }
    void generate(unsigned index, float ts) {
        for (int l=6; l>=0; --l) {
            auto &p = levels[l];
            auto &a = p.history[(count+2)%3];
            auto &b = p.history[count%3];
            auto &t = p.t;
            auto &u = p.u;
            // Gamma and delta have disjoint scratch lifetimes.
            auto estimate = [&](UINT start, Image *prev, Image *out, bool first, bool fine) {
                run(280,{a[0],a[1],b[0],b[1],prev},{t[0],t[1],t[2]},ts,first,fine);
                run(start,{t[0],t[1],t[2]},{u[0],u[1]});
                run(start+1,{u[0],u[1]},{t[0],t[1]});
                run(start+2,{t[0],t[1]},{u[0],u[1]});
                run(start+3,{u[0],u[1],prev,flow[std::min(l,5)]},{out},ts,first,fine);
            };
            estimate(282,l==6 ? nullptr : levels[l+1].motion,p.motion,l==6,false);
            if (l>2) continue;
            auto &coarse = levels[l+1];
            auto *prev = l==2 ? nullptr : coarse.motion;
            estimate(286,prev,p.delta1,false,l==2);
            run(281,{a[0],a[1],b[0],b[1],prev,coarse.delta1},{u[0]},ts,0,l==2);
            run(294,{u[0]},{t[0]});
            run(295,{t[0]},{u[0]});
            run(296,{u[0]},{t[0]});
            run(297,{t[0],coarse.delta2},{p.delta2},ts,0,l==2);
        }
        auto &p = levels[0];
        if (cmd) stamp(3);
        run(256,{frames[1-count%2],frames[count%2],p.motion,p.delta1,p.delta2},{generated[index]},ts,0,0,16);
    }
    void transfer(Image *image, ID3D12Resource *buffer, bool upload) {
        D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
        src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.pResource=buffer;
        src.PlacedFootprint.Footprint={upload ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8_UNORM,
                                       image->w,image->h,1,256};
        dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource=image->resource.Get();
        image->transition(cmd,upload ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE);
        if (upload) cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        else cmd->CopyTextureRegion(&src,0,0,0,&dst,nullptr);
    }
    HRESULT present(IDXGISwapChain3 *swap, unsigned &outputs, unsigned guest_interval) {
        auto now = Clock::now();
        double seconds = std::chrono::duration<double>(now.time_since_epoch()).count();
        auto plan = lsfg_pacer_plan(&pacer,multiplier-1,multiplier,dynamic ? target : 0,seconds);
        unsigned n = unsigned(plan.generations);
        if (!dynamic && n) {
            credit += std::clamp(target*double(pacer.smoothed_interval)-1.,0.,double(n));
            n = unsigned(credit);
            credit -= n;
        }
        if (!plan.warm) {
            count = 0;
            credit = 0;
        }
        if (count < 2) n = 0;
        outputs = 0;
        HRESULT status = S_OK;
        for (unsigned j=0; j<=n; ++j) {
            if (plan.warm) {
                Image back;
                require(swap->GetBuffer(swap->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&back.resource)));
                begin();
                const auto k=count%3;
                auto *real = hvx ? history[k] : frames[count%2];
                bool post=false;
                if (!j) {
                    back.transition(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    real->transition(cmd,D3D12_RESOURCE_STATE_COPY_DEST);
                    cmd->CopyResource(real->resource.Get(),back.resource.Get());
                    stamp(1);
                    if (hvx) {
                        table=k*4;
                        if (auto *read=hvx->reserve(total)) {
                            run(1,{real},{luma});
                            transfer(luma,read,false);
                            post=true;
                        }
                        if (n) {
                            auto *field=hvx->take(total-1,serial);
                            if (field) transfer(vectors,field,true);
                            else n=0;
                        }
                    } else shared();
                    stamp(2);
                }
                if (n || (hvx && count)) {
                    if (j<n) {
                        float t=float(j+1)/float(n+1);
                        if (hvx) {
                            table=k*4+1+j;
                            run(2,{history[(k+1)%3],history[(k+2)%3],vectors},{generated[j]},t);
                        } else generate(j,t);
                        stamp(4);
                    }
                    auto *src = j<n ? generated[j] : (hvx ? history[(k+2)%3] : real);
                    src->transition(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    back.transition(cmd,D3D12_RESOURCE_STATE_COPY_DEST);
                    cmd->CopyResource(back.resource.Get(),src->resource.Get());
                }
                back.transition(cmd,D3D12_RESOURCE_STATE_PRESENT);
                stamp(5);
                submit();
                if (post) hvx->post(total,serial);
            }
            // Space generated frames over the source interval on high refresh
            // displays. Use whole vblanks only when they fit the budget.
            const UINT interval = output_interval(refresh_rate,pacer.smoothed_interval,n,guest_interval);
            status = swap->Present(interval,0);
            if (status != S_OK) {
                count = 0;
                return status;
            }
            ++outputs;
        }
        if (plan.warm) ++count;
        flips += outputs;
        if (++total % 120 == 0) {
            if (hvx) hvx->report();
            double elapsed = std::chrono::duration<double>(now-sampled).count();
            std::printf("[lsfg] frames=%u generated=%u base=%.2f output=%.2f\n",total,flips-120,120/elapsed,flips/elapsed);
            sampled = now;
            flips = 0;
        }
        return status;
    }
};

Presenter::Presenter() : enabled(_wgetenv(L"DM_LSFG_PATH") != nullptr || option("DM_LSFG_HVX",0)) {}
HRESULT Presenter::present(ID3D12Device *device, ID3D12CommandQueue *queue, IDXGISwapChain3 *swap,
                           HWND window, bool vsync) {
    if (enabled) {
        try {
            outputs = 0;
            if (!chain) {
                DXGI_SWAP_CHAIN_DESC1 desc{};
                require(swap->GetDesc1(&desc));
                chain = std::make_shared<Chain>(device,queue,desc,window);
            }
            return chain->present(swap,outputs,guest_interval);
        } catch (const std::exception &e) {
            std::fprintf(stderr,"[RED] LSFG disabled: %s\n",e.what());
            enabled = false;
            chain.reset();
            if (outputs) return S_OK;
        }
    }
    auto result = swap->Present(vsync ? 1 : 0,0);
    outputs = result == S_OK;
    return result;
}
} // namespace windows_lsfg
