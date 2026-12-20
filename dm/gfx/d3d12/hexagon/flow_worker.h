#pragma once
#include "session.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include <stdexcept>
#include <d3d12.h>
#include <wrl/client.h>

namespace windows_lsfg {

// One worker owns the RPC session. A capture stays reserved through its GPU
// fence and CPU copy. Never wait for inference on the presentation thread.
class FlowWorker {
    using Clock=std::chrono::steady_clock;
    using Buffer=Microsoft::WRL::ComPtr<ID3D12Resource>;
    static constexpr unsigned pixels=256*144;
    struct Capture {
        Buffer buffer;
        UINT64 fence=0, frame=0;
        bool busy=false;
    } inputs[4];
    Buffer uploads[8];
    ID3D12Fence *fence;
    nvn_d3d12::HexagonSession session;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    bool stopping=false;
    std::atomic<bool> failed{false};
    std::array<unsigned char,256*18> result{};
    UINT64 result_frame=UINT64_MAX;
    unsigned matched=0, late=0;
    double rpc=0;
    unsigned calls=0;

    std::vector<unsigned char> pair=std::vector<unsigned char>(2*pixels+256);
    void loop() {
        decltype(result) field{};
        UINT64 previous=UINT64_MAX;
        for (;;) {
            Capture *job=nullptr;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock,[&] {
                    for (auto &s:inputs)
                        if (s.fence && (!job || s.frame<job->frame)) job=&s;
                    return stopping || job;
                });
                if (stopping) return;
            }
            void *data=nullptr;
            if (FAILED(fence->SetEventOnCompletion(job->fence,nullptr)) ||
                FAILED(job->buffer->Map(0,nullptr,&data))) {
                failed=true;
                return;
            }
            UINT64 frame=job->frame;
            std::memcpy(pair.data()+pixels,data,pixels);
            D3D12_RANGE empty{};
            job->buffer->Unmap(0,&empty);
            {
                std::lock_guard lock(mutex);
                job->fence=0;
                job->busy=false;
            }
            if (previous!=UINT64_MAX && previous+1==frame) {
                auto start=Clock::now();
                if (!session.flow(pair.data(),field.data())) {
                    failed=true;
                    return;
                }
                std::lock_guard lock(mutex);
                rpc+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                ++calls;
                result=field;
                result_frame=frame;
            }
            std::memcpy(pair.data(),pair.data()+pixels,pixels);
            previous=frame;
        }
    }
public:
    FlowWorker(ID3D12Device *device,ID3D12Fence *completion):fence(completion) {
        auto allocate=[&](Buffer &buffer,bool upload) {
            D3D12_HEAP_PROPERTIES props{};
            props.Type=upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC d{};
            d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width=upload ? result.size() : pixels;
            d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&d,
                upload ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&buffer)))) throw std::runtime_error("Flow buffer allocation failed");
        };
        for (auto &s:inputs) allocate(s.buffer,false);
        for (auto &s:uploads) allocate(s,true);
        if (!session.ready()) throw std::runtime_error("Hexagon unavailable");
        worker=std::thread([this]{loop();});
    }
    ~FlowWorker() {
        {
            std::lock_guard lock(mutex);
            stopping=true;
        }
        wake.notify_one();
        worker.join();
    }
    ID3D12Resource *reserve(UINT64 frame) {
        if (failed) throw std::runtime_error("Hexagon flow worker stopped");
        std::lock_guard lock(mutex);
        auto &s=inputs[frame%4];
        if (s.busy) return nullptr;
        s.busy=true;
        s.frame=frame;
        return s.buffer.Get();
    }
    void post(UINT64 frame,UINT64 value) {
        {
            std::lock_guard lock(mutex);
            inputs[frame%4].fence=value;
        }
        wake.notify_one();
    }
    ID3D12Resource *take(UINT64 frame,UINT64 serial) {
        auto &upload=uploads[serial%8];
        decltype(result) field;
        {
            std::lock_guard lock(mutex);
            if (result_frame!=frame) {
                ++late;
                return nullptr;
            }
            ++matched;
            field=result;
        }
        D3D12_RANGE empty{};
        void *p=nullptr;
        if (FAILED(upload->Map(0,&empty,&p))) throw std::runtime_error("Flow upload failed");
        std::memcpy(p,field.data(),field.size());
        upload->Unmap(0,nullptr);
        return upload.Get();
    }
    void report() {
        std::lock_guard lock(mutex);
        std::printf("[hvx-fg] matched=%u late=%u calls=%u mean_rpc=%.3f ms delay=1 frame\n",
                    matched,late,calls,calls ? rpc/calls : 0.);
        matched=late=calls=0;
        rpc=0;
    }
};
} // namespace windows_lsfg
