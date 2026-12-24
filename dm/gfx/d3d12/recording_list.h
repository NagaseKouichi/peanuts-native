#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <algorithm>
#include <system_error>
#include <new>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <thread>
#include <type_traits>

namespace nvn_d3d12 {

// One producer prepares the next draw while one worker records the previous
// batch. Never call the list from both threads. Direct access drains the ring.
// All resources used here already live through the submission fence.
class RecordingList {
    using List = ID3D12GraphicsCommandList;
    using Invoke = size_t (*)(List *, const std::byte *);
    struct alignas(64) Batch {
        List *list;
        size_t size;
        alignas(8) std::byte data[8192];
    };
    struct Queue {
        static constexpr unsigned capacity = 16;
        Batch batches[capacity];
        alignas(64) std::atomic<unsigned> finished{0};
        alignas(64) std::atomic<unsigned> published{0};
        size_t used = 0;
        std::thread worker;

        Queue() : worker([this] {
            for (unsigned index = 0;; ++index) {
                published.wait(index, std::memory_order_acquire);
                const auto &batch = batches[index % capacity];
                if (!batch.list) return;
                for (size_t offset = 0; offset < batch.size;) {
                    Invoke invoke;
                    std::memcpy(&invoke, batch.data + offset, sizeof(invoke));
                    offset += invoke(batch.list, batch.data + offset + sizeof(invoke));
                }
                finished.store(index + 1, std::memory_order_release);
                finished.notify_one();
            }
        }) {}

        void publish(List *list)
        {
            const unsigned index = published.load(std::memory_order_relaxed);
            auto &batch = batches[index % capacity];
            batch.list = list;
            batch.size = used;
            used = 0;
            published.store(index + 1, std::memory_order_release);
            published.notify_one();
        }

        void drain(List *list)
        {
            if (used) publish(list);
            const unsigned end = published.load(std::memory_order_relaxed);
            for (auto i = finished.load(); i != end; i = finished.load()) finished.wait(i);
        }

        ~Queue()
        {
            // RecordingList drained the last batch before destroying us.
            publish(nullptr);
            worker.join();
        }
    };

    Microsoft::WRL::ComPtr<List> list_;
    std::unique_ptr<Queue> queue_;
    Queue *active_ = nullptr;
    bool unavailable_ = false;

public:
    ~RecordingList() { drain(); }

    void drain() { if (active_) active_->drain(list_.Get()); }

    bool enable(bool enabled)
    {
        drain();
        if (enabled && !queue_ && !unavailable_) {
            try {
                queue_ = std::make_unique<Queue>();
            } catch (const std::system_error &) {
                unavailable_ = true;
            } catch (const std::bad_alloc &) {
                unavailable_ = true;
            }
        }
        active_ = enabled ? queue_.get() : nullptr;
        return active_ != nullptr;
    }

    Microsoft::WRL::ComPtr<List> &native() { drain(); return list_; }
    List *Get() { return native().Get(); }
    List *operator->() { return Get(); }

    // Store the command inline. Only value captures are safe. Copy transient
    // arrays and structures, never pass pointers to the caller's stack.
    template<class F>
    void record(F command)
    {
        auto *queue = active_;
        if (!queue) return command(list_.Get());
        static_assert(std::is_trivially_destructible_v<F> && alignof(F) <= 8);
        constexpr size_t bytes = (sizeof(Invoke) + sizeof(F) + 7) & ~size_t{7};
        static_assert(bytes <= sizeof(Batch::data));
        if (queue->used + bytes > sizeof(Batch::data)) queue->publish(list_.Get());
        const unsigned index = queue->published.load(std::memory_order_relaxed);
        // At most capacity batches are outstanding. Reuse the oldest only
        // after the worker has consumed its last command, including at wrap.
        if (!queue->used && index - queue->finished.load() >= Queue::capacity)
            queue->finished.wait(index - Queue::capacity);
        auto *out = queue->batches[index % Queue::capacity].data + queue->used;
        const Invoke invoke = [](List *list, const std::byte *data) {
            (*reinterpret_cast<const F *>(data))(list);
            return bytes;
        };
        std::memcpy(out, &invoke, sizeof(invoke));
        new (out + sizeof(invoke)) F(command);
        queue->used += bytes;
    }

    template<auto Method, class... Args>
    void call(Args... args)
    {
        static_assert(((!std::is_pointer_v<Args> || std::is_base_of_v<IUnknown, std::remove_pointer_t<Args>>) && ...));
        record([=](List *list) { (list->*Method)(args...); });
    }

    void vertices(UINT count, const D3D12_VERTEX_BUFFER_VIEW *views)
    {
        if (!active_ || count > 32) return Get()->IASetVertexBuffers(0, count, views);
        const auto bind = [=, this]<size_t N>() {
            std::array<D3D12_VERTEX_BUFFER_VIEW, N> copy{};
            std::copy_n(views, count, copy.begin());
            record([=](List *list) { list->IASetVertexBuffers(0, count, copy.data()); });
        };
        if (count <= 4) bind.template operator()<4>();
        else if (count <= 8) bind.template operator()<8>();
        else bind.template operator()<32>();
    }

    void targets(UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE *views, const D3D12_CPU_DESCRIPTOR_HANDLE *depth)
    {
        if (!active_ || count > 8) return Get()->OMSetRenderTargets(count, views, FALSE, depth);
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 8> copy{};
        std::copy_n(views, count, copy.begin());
        auto dsv = depth ? *depth : D3D12_CPU_DESCRIPTOR_HANDLE{};
        record([=](List *list) { list->OMSetRenderTargets(count, copy.data(), FALSE, dsv.ptr ? &dsv : nullptr); });
    }
};

} // namespace nvn_d3d12
