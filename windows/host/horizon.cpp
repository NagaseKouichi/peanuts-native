#include "horizon.h"
#include "linear_write_watch.h"
#include "graphics_bridge.h"
#include "guest_audio.h"
#include "audio_out.h"
#include "amiibo_platform.h"
#include "hid_input.h"
#include "hipc.h"
#include "nso_module.h"
#include "movie_platform.h"
#include "nintendo_ext_font.h"

#include <windows.h>
#include <bcrypt.h>
#include <winternl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <iterator>
#include <map>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr uint64_t page_size = 0x1000;
constexpr uint64_t heap_step = 0x200000;
constexpr uint64_t code_region_size = 0x10000000;
constexpr uint64_t default_region_size = 0x10000000;
constexpr uint64_t default_thread_stack = 0x100000;
constexpr uint64_t host_thread_stack_minimum = 0x10000;
constexpr uint64_t result_out_of_memory = 0xD001;
constexpr uint64_t result_invalid_size = 0xCA01;
constexpr uint64_t result_invalid_address = 0xCC01;
constexpr uint64_t result_invalid_priority = 0xCE01;
constexpr uint64_t result_invalid_memory = 0xD401;
constexpr uint64_t result_invalid_permission = 0xD801;
constexpr uint64_t result_invalid_handle = 0xE401;
constexpr uint64_t result_not_implemented = 0xF001;
constexpr uint32_t permission_locked = 0x10;
constexpr uint32_t main_thread_handle = 0x1000;
constexpr uint32_t current_thread_handle = 0xffff8000;
constexpr uint32_t main_thread_id = 0x51;
constexpr uint32_t main_thread_priority = 44;
constexpr uint32_t transfer_handle_base = 0x40000000;
constexpr uint64_t result_timed_out = 0xea01;
constexpr uint64_t result_cancelled = 0xec01;
constexpr uint64_t result_invalid_state = 0xfa01;
constexpr uint64_t result_limit_reached = 0x10801;

uint64_t environment_number(const char *name, uint64_t fallback)
{
    const char *value = std::getenv(name);
    if (!value || !*value) return fallback;
    char *end = nullptr;
    errno = 0;
    const uint64_t number = std::strtoull(value, &end, 0);
    if (*value < '0' || *value > '9' || *end || errno)
        throw std::invalid_argument(std::string("Invalid integer for ") + name);
    return number;
}

struct MemoryLayout {
    uint64_t alias = default_region_size;
    uint64_t stack = default_region_size;
    uint64_t app_pool = 0xcd500000;
    uint64_t system_resource = 0;
    uint64_t program_id = 0;
    uint64_t stdalloc_cap = 0;

    explicit MemoryLayout(bool game)
    {
        if (!game) return;
        alias = environment_number("DM_HORIZON_ALIAS_SIZE", alias);
        stack = environment_number("DM_HORIZON_STACK_SIZE", stack);
        app_pool = environment_number("DM_HORIZON_APP_POOL", app_pool);
        system_resource = environment_number("DM_HORIZON_SYSTEM_RESOURCE", system_resource);
        program_id = environment_number("DM_HORIZON_PROGRAM_ID", program_id);
        stdalloc_cap = environment_number("DM_HORIZON_STDALLOC_CAP", stdalloc_cap);
    }
};

class Arbitration {
public:
    struct SignalSite {
        uint32_t thread = 0, priority = 0;
        uint64_t caller = 0;
    };

    struct AddressWaitSample {
        LARGE_INTEGER queued{}, signalled{}, returned{};
        DWORD signal_thread = 0;
        bool capture_affinity = false;
        SignalSite signal{};
        HANDLE prior_signaler = nullptr;
        DWORD prior_signal_thread = 0;
        ULONG64 producer_cycles_begin = 0, producer_cycles_end = 0;
        DWORD signal_processor = 0;
        DWORD_PTR signal_affinity = 0;
    };

    uint64_t dispatch(uint32_t number, const uint64_t *r, uint32_t priority,
                      AddressWaitSample *sample = nullptr, const SignalSite *signal = nullptr,
                      unsigned spin_us = 0, bool *spin_acquired = nullptr) noexcept
    {
        struct Guard {
            SRWLOCK &lock;
            explicit Guard(SRWLOCK &value) : lock(value) { AcquireSRWLockExclusive(&lock); }
            ~Guard() { ReleaseSRWLockExclusive(&lock); }
        } guard(lock_);
        const auto timeout = std::bit_cast<int64_t>(r[3]);
        switch (number) {
        case 0x1a:
            if (word(r[1]).load() == (static_cast<uint32_t>(r[0]) | waiters_bit))
                return wait({Kind::mutex, r[1], 0, static_cast<uint32_t>(r[2]), priority}, -1, spin_us, spin_acquired);
            return 0;
        case 0x1b:
            handoff(r[0]);
            return 0;
        case 0x1c: {
            // Publish the condition key before unlocking. The SDK can read the
            // key and skip the signal syscall using only user-mode operations.
            word(r[1]).store(1);
            handoff(r[0]);
            const auto status = wait({Kind::condition, r[0], r[1], static_cast<uint32_t>(r[2]), priority}, timeout);
            if (!pick(Kind::condition, r[1])) word(r[1]).store(0);
            return status;
        }
        case 0x1d: {
            const auto count = static_cast<int32_t>(r[1]);
            for (int32_t i = 0; count <= 0 || i < count; ++i) {
                auto *node = pick(Kind::condition, r[0]);
                if (!node) break;
                acquire(*node);
            }
            if (!pick(Kind::condition, r[0])) word(r[0]).store(0);
            return 0;
        }
        case 0x34: {
            const auto mode = static_cast<uint32_t>(r[1]);
            const auto value = static_cast<uint32_t>(r[2]);
            if (mode == 3) {
                if (std::atomic_ref(*reinterpret_cast<uint64_t *>(r[0])).load() != r[2])
                    return result_invalid_state;
            } else {
                if (mode > 2) return 0x1c01;
                auto memory = word(r[0]);
                auto observed = memory.load();
                if (mode == 2) {
                    if (observed != value) return result_invalid_state;
                } else {
                    do {
                        if (static_cast<int32_t>(observed) >= static_cast<int32_t>(value)) return result_invalid_state;
                    } while (mode == 1 && !memory.compare_exchange_weak(observed, observed - 1));
                }
            }
            Waiter node{Kind::address, r[0], 0, 0, priority};
            node.sample = sample;
            return wait(node, timeout);
        }
        case 0x35: {
            const auto mode = static_cast<uint32_t>(r[1]);
            const auto count = static_cast<int32_t>(r[3]);
            if (mode > 2) return 0x1c01;
            if (mode) {
                auto expected = static_cast<uint32_t>(r[2]);
                auto replacement = expected + 1;
                if (mode == 2) {
                    int waiting = 0;
                    for (auto *node = waiters_; node; node = node->next)
                        if (!notified(*node) && node->kind == Kind::address && node->address == r[0]) ++waiting;
                    if (waiting) replacement = count <= 0 ? expected - 2 : waiting <= count ? expected - 1 : expected;
                }
                if (!word(r[0]).compare_exchange_strong(expected, replacement)) return result_invalid_state;
            }
            for (int32_t i = 0; count <= 0 || i < count; ++i) {
                auto *node = pick(Kind::address, r[0]);
                if (!node) break;
                if (node->sample && signal) node->sample->signal = *signal;
                wake(*node);
            }
            return 0;
        }
        default:
            return result_not_implemented;
        }
    }

private:
    enum class Kind { mutex, condition, address };
    struct Waiter {
        Kind kind;
        uint64_t address, key;
        uint32_t tag, priority;
        uint64_t order = 0;
        Waiter *next = nullptr;
        CONDITION_VARIABLE ready = CONDITION_VARIABLE_INIT;
        bool signalled = false;
        AddressWaitSample *sample = nullptr;
    };
    static constexpr uint32_t waiters_bit = 0x40000000;
    SRWLOCK lock_ = SRWLOCK_INIT;
    Waiter *waiters_ = nullptr;
    uint64_t next_order_ = 0;

    static std::atomic_ref<uint32_t> word(uint64_t address) noexcept
    {
        return std::atomic_ref(*reinterpret_cast<uint32_t *>(address));
    }

    static bool notified(Waiter &node) noexcept
    {
        return std::atomic_ref(node.signalled).load(std::memory_order_acquire);
    }

    Waiter *pick(Kind kind, uint64_t address, const Waiter *skip = nullptr) const noexcept
    {
        Waiter *best = nullptr;
        for (auto *node = waiters_; node; node = node->next) {
            if (node == skip || notified(*node) || node->kind != kind ||
                (kind == Kind::condition ? node->key : node->address) != address)
                continue;
            if (!best || node->priority < best->priority ||
                (node->priority == best->priority && node->order < best->order))
                best = node;
        }
        return best;
    }

    static void wake(Waiter &node) noexcept
    {
        std::atomic_ref(node.signalled).store(true, std::memory_order_release);
        if (node.sample) QueryPerformanceCounter(&node.sample->signalled);
        if (node.sample && node.sample->capture_affinity) {
            node.sample->signal_thread = GetCurrentThreadId();
            auto *thread = GetCurrentThread();
            if (node.sample->signal_thread == node.sample->prior_signal_thread)
                QueryThreadCycleTime(thread, &node.sample->producer_cycles_end);
            node.sample->signal_processor = GetCurrentProcessorNumber();
            GROUP_AFFINITY affinity{};
            if (GetThreadGroupAffinity(thread, &affinity)) node.sample->signal_affinity = affinity.Mask;
        }
        WakeConditionVariable(&node.ready);
    }

    void handoff(uint64_t address) noexcept
    {
        auto *node = pick(Kind::mutex, address);
        if (!node) {
            word(address).store(0);
            return;
        }
        word(address).store(node->tag | (pick(Kind::mutex, address, node) ? waiters_bit : 0));
        wake(*node);
    }

    void acquire(Waiter &node) noexcept
    {
        auto mutex = word(node.address);
        uint32_t observed = mutex.load();
        while (!mutex.compare_exchange_weak(observed, observed ? observed | waiters_bit : node.tag)) {}
        if (!observed) wake(node);
        else {
            node.kind = Kind::mutex;
            node.order = next_order_++;
        }
    }

    uint64_t wait(Waiter node, int64_t ns, unsigned spin_us = 0, bool *spin_acquired = nullptr) noexcept
    {
        if (!ns) return result_timed_out;
        node.order = next_order_++;
        node.next = waiters_;
        waiters_ = &node;
        if (node.sample) {
            if (node.sample->prior_signaler)
                QueryThreadCycleTime(node.sample->prior_signaler, &node.sample->producer_cycles_begin);
            QueryPerformanceCounter(&node.sample->queued);
        }
        if (spin_us) {
            static const int64_t frequency = [] {
                LARGE_INTEGER value;
                QueryPerformanceFrequency(&value);
                return value.QuadPart;
            }();
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            const auto deadline = now.QuadPart + (frequency * spin_us + 999999) / 1000000;
            // The waiter keeps its place and the normal handoff owns the lock word.
            ReleaseSRWLockExclusive(&lock_);
            while (!notified(node) && now.QuadPart < deadline) {
                YieldProcessor();
                QueryPerformanceCounter(&now);
            }
            *spin_acquired = notified(node);
            AcquireSRWLockExclusive(&lock_);
        }
        const uint64_t start = GetTickCount64();
        const uint64_t duration = ns < 0 ? 0 : ns / 1000000 + (ns % 1000000 != 0);
        while (!notified(node)) {
            const auto elapsed = GetTickCount64() - start;
            if (ns >= 0 && elapsed >= duration) break;
            const auto ms = ns < 0 ? INFINITE : static_cast<DWORD>(std::min<uint64_t>(duration - elapsed, INFINITE - 1));
            if (!SleepConditionVariableSRW(&node.ready, &lock_, ms, 0) && GetLastError() != ERROR_TIMEOUT)
                break;
        }
        auto **link = &waiters_;
        while (*link != &node) link = &(*link)->next;
        *link = node.next;
        if (node.sample) QueryPerformanceCounter(&node.sample->returned);
        return notified(node) ? 0 : result_timed_out;
    }
};

bool is_main_thread(uint64_t handle) noexcept
{
    const auto value = static_cast<uint32_t>(handle);
    return value == main_thread_handle || value == current_thread_handle;
}

void current_guest_stack_info(uint64_t *base, uint64_t *size) noexcept
{
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    if (base) *base = low;
    if (size) *size = high - low;
}

void flush_guest_data_cache(const void *, size_t size) noexcept
{
    // Guest RAM is coherent Windows memory. Devices see it through the host
    // APIs, which own cache maintenance for their mapped or uploaded buffers.
    if (size) std::atomic_thread_fence(std::memory_order_seq_cst);
}

uint32_t finish_offline_play_report(void *) noexcept { return 0; }
uint32_t finish_offline_user_play_report(void *, const void *) noexcept { return 0; }
uint32_t finish_offline_play_report_transmission() noexcept { return 0; }
void initialize_offline_friends() noexcept {}
uint32_t initialize_offline_network() noexcept { return 0; }
uint32_t initialize_offline_sockets(void *, uint64_t, uint64_t, int) noexcept { return 0; }
bool offline_network_available() noexcept { return false; }
uint32_t offline_friend_list_available(bool *available, const void *) noexcept
{
    *available = false;
    return 0;
}
uint32_t offline_play_history_key(void *, const void *, bool) noexcept { return 0x2a2; }
void offline_pseudo_device_id(void *out) noexcept
{
    // Use the same local UUID as the other offline hosts.
    constexpr std::array<uint8_t, 16> id{0x78, 0x62, 0x6c, 0x00, 0x53, 0x57, 0x4e, 0x41,
                                         0x54, 0x49, 0x56, 0x45, 0x31, 0x30, 0x30, 0x31};
    std::memcpy(out, id.data(), id.size());
}

std::atomic<uint64_t> applet_volume_balance{uint64_t{0x3f800000} << 32 | 0x3f800000};

void get_applet_volume_balance(float *system, float *application) noexcept
{
    const auto balance = applet_volume_balance.load();
    *system = std::bit_cast<float>(static_cast<uint32_t>(balance));
    *application = std::bit_cast<float>(static_cast<uint32_t>(balance >> 32));
}

void set_applet_volume_balance(float system, float application) noexcept
{
    applet_volume_balance.store(uint64_t(std::bit_cast<uint32_t>(application)) << 32 |
                                std::bit_cast<uint32_t>(system));
}

void pop_pushed_open_users(int *count, void *, int) noexcept
{
    // The Windows launcher uses the preselected-user channel. It never pushes
    // an already-open group of users into a new guest process.
    *count = 0;
}

[[noreturn]] void fail(const char *operation)
{
    throw std::system_error(GetLastError(), std::system_category(), operation);
}

class ThreadSlots {
public:
    struct State {
        std::array<uint64_t, 4> values{};
        alignas(16) std::array<uint32_t, 0x200 / 4> region{};
        alignas(16) std::array<std::byte, 0x400> thread_object{};
        alignas(16) std::array<std::byte, 8192> elf_tls{};
    };

    ThreadSlots()
    {
        index_ = TlsAlloc();
        if (index_ == TLS_OUT_OF_INDEXES) fail("Allocate Windows guest TLS slot");
        if (index_ >= 64 || !attach(main_, main_thread_id)) {
            TlsFree(index_);
            throw std::runtime_error("Windows guest needs an inline TEB TLS slot");
        }
        // The rewriter loads this slot with x18. Check the SDK layout against the
        // Win32 TLS API before handing the offset to any executable module.
        void *stored;
        std::memcpy(&stored, reinterpret_cast<const std::byte *>(NtCurrentTeb()) + offset(), sizeof(stored));
        if (stored != &main_) {
            TlsFree(index_);
            throw std::runtime_error("The Windows TEB TLS layout does not match the SDK");
        }
    }
    ~ThreadSlots() { TlsFree(index_); }
    uint64_t offset() const { return offsetof(TEB, TlsSlots) + index_ * sizeof(void *); }

    bool attach(State &state, uint32_t id) noexcept
    {
        state.values[2] = reinterpret_cast<uint64_t>(state.region.data());
        state.values[1] = reinterpret_cast<uint64_t>(state.elf_tls.data());
        // Horizon publishes the thread ID and initial SDK thread object in the TLR.
        state.region[0x110 / sizeof(uint32_t)] = id;
        const auto thread_object = reinterpret_cast<uint64_t>(state.thread_object.data());
        std::memcpy(state.region.data() + 0x1f8 / sizeof(uint32_t), &thread_object, sizeof(thread_object));
        return TlsSetValue(index_, &state) != 0;
    }
    void set_x18(uint64_t value) noexcept { state().values[0] = value; }
    std::span<uint32_t, 64> message() noexcept { return std::span(state().region).first<64>(); }

private:
    State &state() noexcept { return *static_cast<State *>(TlsGetValue(index_)); }
    DWORD index_;
    State main_{};
};

class AddressSpace {
public:
    AddressSpace(uint64_t capacity, MemoryLayout layout) : layout_(layout), capacity_(capacity)
    {
        constexpr uint64_t address_limit = uint64_t{1} << 39;
        if (!capacity || capacity % heap_step || capacity >= address_limit)
            throw std::invalid_argument("Windows Horizon heap capacity must be a multiple of 2 MiB");
        if (!layout_.alias || !layout_.stack || !layout_.app_pool ||
            (layout_.alias | layout_.stack) % heap_step ||
            layout_.alias >= address_limit || layout_.stack >= address_limit ||
            reservation_size() >= address_limit)
            throw std::invalid_argument("Invalid Windows Horizon address-space layout");
        alias_protection_.resize(layout_.alias / page_size);
        reserve_ = nullptr;
        if (std::getenv("DM_HORIZON_WRITE_WATCH"))
            reserve_ = static_cast<std::byte *>(VirtualAlloc(nullptr, reservation_size(),
                                                             MEM_RESERVE | MEM_WRITE_WATCH, PAGE_NOACCESS));
        watched_ = reserve_ != nullptr;
        if (!reserve_)
            reserve_ = static_cast<std::byte *>(VirtualAlloc(nullptr, reservation_size(), MEM_RESERVE, PAGE_NOACCESS));
        if (!reserve_) fail("Reserve Windows Horizon memory regions");
        base_ = reserve_ + code_region_size + layout_.alias + layout_.stack;
    }
    ~AddressSpace() { VirtualFree(reserve_, 0, MEM_RELEASE); }

    uint64_t base() const noexcept { return reinterpret_cast<uint64_t>(base_); }
    uint64_t capacity() const noexcept { return capacity_; }
    uint64_t committed_heap_size() const noexcept { return size_; }
    uint64_t committed_alias_size() const noexcept { return alias_committed_; }
    const MemoryLayout &layout() const noexcept { return layout_; }
    GuestRegion open() const noexcept { return {base(), size_, 5, 3}; }
    GuestRegion free() const noexcept { return {base() + size_, capacity_ - size_, 0, 0}; }
    GuestRegion full() const noexcept { return {reinterpret_cast<uint64_t>(reserve_), reservation_size(), 0, 0}; }
    std::span<std::byte> code() const noexcept { return {reserve_, code_region_size}; }
    GuestRegion code_region() const noexcept { return {full().address, code_region_size, 0, 0}; }
    GuestRegion alias() const noexcept { return {full().address + code_region_size, layout_.alias, 0, 0}; }
    GuestRegion stack_region() const noexcept { return {alias().address + layout_.alias, layout_.stack, 0, 0}; }

    GuestRegion alias_range_at(uint64_t address) const noexcept
    {
        const auto region = alias();
        if (!region.contains(address)) return {};
        if (alias_hot_.contains(address)) return alias_hot_;
        for (const auto &entry : alias_ranges_) {
            if (!entry.contains(address)) continue;
            alias_hot_ = entry;
            return entry;
        }
        MEMORY_BASIC_INFORMATION pages;
        if (!VirtualQuery(reinterpret_cast<const void *>(address), &pages, sizeof(pages))) return {};
        const auto start = reinterpret_cast<uint64_t>(pages.BaseAddress);
        const auto first = std::max(start, region.address);
        const auto end = std::min(start + pages.RegionSize, region.address + region.size);
        const bool committed = pages.State == MEM_COMMIT;
        const unsigned permission = committed ?
            pages.Protect == PAGE_READWRITE ? 3u : pages.Protect == PAGE_READONLY ? 1u : 0u : 0u;
        alias_hot_ = {first, end - first, committed ? 5u : 0u, permission};
        // VirtualQuery starts at the queried page. A lookup farther back in
        // the same region covers the entire previously cached suffix.
        for (auto &entry : alias_ranges_) {
            if (entry.address >= first && entry.address < end) {
                entry = alias_hot_;
                return alias_hot_;
            }
        }
        alias_ranges_[alias_range_next_] = alias_hot_;
        alias_range_next_ = (alias_range_next_ + 1) % alias_ranges_.size();
        return alias_hot_;
    }

    bool alias_accessible(uint64_t address, uint64_t size, bool write) const noexcept
    {
        const auto region = alias();
        if (!region.contains(address, size) || !region.contains(address)) return false;
        const size_t first = (address - region.address) / page_size;
        const auto protection = alias_protection_[first];
        if (protection != PAGE_READWRITE && (write || protection != PAGE_READONLY)) return false;
        // Keep the single protection run required by the old VirtualQuery check.
        const size_t last = (address - region.address + (size ? size - 1 : 0)) / page_size;
        for (size_t page = first + 1; page <= last; ++page)
            if (alias_protection_[page] != protection) return false;
        return true;
    }

    std::optional<uint64_t> alias_committed_in(uint64_t address, uint64_t size) const noexcept
    {
        uint64_t mapped = 0;
        const auto end = address + size;
        for (uint64_t cursor = address; cursor < end;) {
            const auto region = alias_range_at(cursor);
            if (!region.size) return std::nullopt;
            const auto next = std::min(end, region.address + region.size);
            if (region.state) mapped += next - cursor;
            cursor = next;
        }
        return mapped;
    }

    uint64_t map_physical(uint64_t address, uint64_t size, uint64_t room, bool commit) noexcept
    {
        const auto mapped = alias_committed_in(address, size);
        if (!mapped) return result_invalid_memory;
        auto *target = reinterpret_cast<void *>(address);
        if (commit) {
            if (size - *mapped > room) return result_limit_reached;
            // MEM_COMMIT preserves the contents of pages already committed.
            if (!VirtualAlloc(target, size, MEM_COMMIT, PAGE_READWRITE)) return result_out_of_memory;
            alias_committed_ += size - *mapped;
        } else {
            if (!VirtualFree(target, size, MEM_DECOMMIT)) return result_invalid_memory;
            watch_.invalidate();
            alias_committed_ -= *mapped;
        }
        update_alias_pages(address, size, commit ? PAGE_READWRITE : 0);
        return 0;
    }

    bool heap_accessible(uint64_t address, uint64_t size, bool write) const noexcept
    {
        const size_t first = (address - base()) / page_size;
        const size_t last = (address - base() + size - 1) / page_size;
        const uint8_t allowed = write ? PAGE_READWRITE : PAGE_READWRITE | PAGE_READONLY;
        for (size_t page = first; page <= last; ++page)
            if (!(heap_protection_[page] & allowed)) return false;
        return true;
    }

    bool protect(uint64_t address, uint64_t size, DWORD protection, DWORD &previous) noexcept
    {
        if (!VirtualProtect(reinterpret_cast<void *>(address), size, protection, &previous)) return false;
        if (open().contains(address, size)) {
            const auto first = heap_protection_.begin() + (address - base()) / page_size;
            std::fill_n(first, size / page_size, static_cast<uint8_t>(protection));
        }
        if (alias().contains(address, size)) update_alias_pages(address, size, protection);
        return true;
    }

    uint64_t resize(uint64_t size) noexcept
    {
        if (size % heap_step) return result_invalid_size;
        if (size > capacity_) return result_out_of_memory;
        if (size > size_) {
            try {
                heap_protection_.reserve(size / page_size);
            } catch (const std::bad_alloc &) {
                return result_out_of_memory;
            }
        }
        if (size > size_ && !VirtualAlloc(base_ + size_, size - size_, MEM_COMMIT, PAGE_READWRITE))
            return result_out_of_memory;
        if (size < size_ && !VirtualFree(base_ + size, size_ - size, MEM_DECOMMIT))
            return result_invalid_size;
        if (size < size_) watch_.invalidate();
        heap_protection_.resize(size / page_size, PAGE_READWRITE);
        size_ = size;
        return 0;
    }

    bool linear_unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept
    {
        if (watched_ && (open().contains(address, size) || alias().contains(address, size)))
            return watch_.unchanged(address, size, ticket);
        ticket = 0;
        return false;
    }

private:
    bool watched_ = false;
    LinearWriteWatch watch_;
    // Only map_physical and protect change alias mappings, under the SVC
    // lock. Keep access checks local to the pages touched by the caller.
    // QueryMemory still needs the exact extent from the Windows region.
    std::vector<uint8_t> alias_protection_;
    void update_alias_pages(uint64_t address, uint64_t size, DWORD protection) noexcept
    {
        const auto first = alias_protection_.begin() + (address - alias().address) / page_size;
        std::fill_n(first, size / page_size, static_cast<uint8_t>(protection));
        alias_hot_ = {};
        alias_ranges_.fill({});
        alias_range_next_ = 0;
    }

    uint64_t reservation_size() const noexcept { return code_region_size + layout_.alias + layout_.stack + capacity_; }
    const MemoryLayout layout_;
    std::byte *reserve_, *base_;
    uint64_t capacity_, size_ = 0, alias_committed_ = 0;
    // The host owns heap commits and permissions. Under the SVC lock, check
    // the touched pages without VirtualQuery scanning the rest of the heap.
    std::vector<uint8_t> heap_protection_;
    // Alias mutations are serialized with checks by Invocation's SVC lock.
    mutable GuestRegion alias_hot_{};
    mutable std::array<GuestRegion, 48> alias_ranges_{};
    mutable size_t alias_range_next_ = 0;
};

class GuestClock {
public:
    explicit GuestClock(uint64_t rate) : rate_(rate)
    {
        if (rate != 19200000 && rate != 31250000)
            throw std::invalid_argument("Horizon tick rate must be 19200000 or 31250000 Hz");
        if (!QueryPerformanceFrequency(&frequency_) || !QueryPerformanceCounter(&origin_))
            fail("Read Windows performance counter");
        FILETIME time;
        GetSystemTimePreciseAsFileTime(&time);
        const uint64_t tick = (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        epoch_seconds_ = tick / 10000000 - 11644473600;
        epoch_fraction_ns_ = tick % 10000000 * 100;
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(source_id_.data()), sizeof(source_id_),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            throw std::runtime_error("Create Horizon steady clock source ID");
    }

    uint64_t ticks() const noexcept
    {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const auto delta = static_cast<uint64_t>(now.QuadPart - origin_.QuadPart);
        const auto frequency = static_cast<uint64_t>(frequency_.QuadPart);
        return delta / frequency * rate_ + delta % frequency * rate_ / frequency;
    }

    bool sleep(int64_t ns, bool short_sleeps = false) const noexcept
    {
        if (ns <= 0) {
            SwitchToThread();
            return true;
        }
        // A high-resolution timer can still delay a short poll by hundreds
        // of microseconds. Limit active waiting to one request per millisecond
        // per thread so a polling loop must still give up its processor.
        if (short_sleeps && ns <= 50000) {
            static thread_local int64_t next_allowed = 0;
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            if (now.QuadPart >= next_allowed) {
                const auto hz = frequency_.QuadPart;
                next_allowed = now.QuadPart + (hz + 999) / 1000;
                // Round up and include a tick for the phase of the initial read.
                const auto deadline = now.QuadPart + (ns * hz + 999999999) / 1000000000 + 1;
                do {
                    YieldProcessor();
                    QueryPerformanceCounter(&now);
                } while (now.QuadPart < deadline);
                return true;
            }
        }
        const auto timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                   TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer) return false;
        LARGE_INTEGER due;
        due.QuadPart = -(ns / 100 + (ns % 100 != 0));
        const bool slept = SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) &&
                           WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0;
        CloseHandle(timer);
        return slept;
    }

    // ClockSnapshot uses the same steady source and epoch as the shared
    // time page. Network fields remain empty on an offline host.
    uint32_t snapshot(uint8_t *out) const noexcept
    {
        const auto tick = ticks();
        const uint64_t steady = tick / rate_ +
            (tick % rate_ * 1000000000 + epoch_fraction_ns_ * rate_) / (rate_ * 1000000000);
        const std::time_t seconds = epoch_seconds_ + steady;
        std::tm utc{};
        if (gmtime_s(&utc, &seconds)) return 0xcc01;
        std::memset(out, 0, 0xd0);
        std::memcpy(out, &epoch_seconds_, 8);
        std::memcpy(out + 0x10, source_id_.data(), 16);
        std::memcpy(out + 0x40, &seconds, 8);
        const uint16_t year = utc.tm_year + 1900;
        std::memcpy(out + 0x50, &year, 2);
        out[0x52] = utc.tm_mon + 1;
        out[0x53] = utc.tm_mday;
        out[0x54] = utc.tm_hour;
        out[0x55] = utc.tm_min;
        out[0x56] = utc.tm_sec;
        std::memcpy(out + 0x60, &utc.tm_wday, 4);
        std::memcpy(out + 0x64, &utc.tm_yday, 4);
        std::memcpy(out + 0x68, "UTC", 4);
        std::memcpy(out + 0x90, &steady, 8);
        std::memcpy(out + 0x98, source_id_.data(), 16);
        std::memcpy(out + 0xa8, "Etc/UTC", 8);
        out[0xcd] = 1;
        return 0;
    }

    void write_time_page(std::byte *page) const noexcept
    {
        struct TimePoint { uint64_t value; std::array<uint64_t, 2> source; };
        struct ClockContext { uint64_t offset; TimePoint reference; };
        static_assert(sizeof(TimePoint) == 0x18 && sizeof(ClockContext) == 0x20);
        // The zero sequence counter selects the first copy of each record.
        // The network clock has no matching source ID until it is synchronized.
        const TimePoint steady{epoch_fraction_ns_, source_id_};
        const ClockContext local{epoch_seconds_, {0, source_id_}};
        std::memcpy(page + 0x08, &steady, sizeof(steady));
        std::memcpy(page + 0x40, &local, sizeof(local));
    }

private:
    uint64_t rate_;
    uint64_t epoch_seconds_, epoch_fraction_ns_;
    std::array<uint64_t, 2> source_id_;
    LARGE_INTEGER frequency_{}, origin_{};
};

struct SharedFontData {
    uint32_t type = 0, padding = 0;
    const void *address = nullptr;
    uint64_t size = 0;
};
static_assert(sizeof(SharedFontData) == 0x18);

class WindowsFonts {
public:
    static constexpr uint32_t extension_type = 5;
    static constexpr size_t count = extension_type + 1;

    ~WindowsFonts()
    {
        for (const auto &font : fonts_) if (font.address) UnmapViewOfFile(font.address);
    }

    bool available()
    {
        if (checked_) return fonts_[0].address != nullptr;
        checked_ = true;
        wchar_t root[MAX_PATH];
        const auto length = GetWindowsDirectoryW(root, MAX_PATH);
        if (!length || length >= MAX_PATH) return false;
        const auto folder = std::filesystem::path(root) / L"Fonts";
        constexpr std::array names{L"meiryo.ttc", L"simhei.ttf", L"SimsunExtG.ttf", L"msjh.ttc", L"malgun.ttf"};
        static_assert(names.size() == extension_type);
        for (uint32_t i = 0; i < names.size(); ++i) fonts_[i] = open_font(folder / names[i], i);
        if (!fonts_[0].address) fonts_[0] = open_font(folder / L"segoeui.ttf", 0);
        const auto font_dir = _wgetenv(L"DM_FONT_DIR");
        if (font_dir && *font_dir) {
            const auto user = std::filesystem::path(font_dir);
            constexpr std::array user_names{L"standard.ttf", L"cjk_sc.ttf", L"cjk_sc_ext.ttf", L"cjk_tc.ttf",
                                            L"cjk_kr.ttf", L"nintendo_ext.ttf"};
            for (uint32_t i = 0; i < count; ++i) {
                const auto custom = open_font(user / user_names[i], i);
                if (!custom.address) continue;
                if (fonts_[i].address) UnmapViewOfFile(fonts_[i].address);
                fonts_[i] = custom;
            }
        }
        return fonts_[0].address != nullptr;
    }

    SharedFontData font(uint32_t type) const noexcept
    {
        if (type == extension_type && !fonts_[type].address)
            return {type, 0, nintendo_ext_font, sizeof(nintendo_ext_font)};
        auto result = fonts_[type].address ? fonts_[type] : fonts_[0];
        result.type = type;
        return result;
    }

    bool owns(const void *address, uint32_t bytes) const noexcept
    {
        if (address == nintendo_ext_font && bytes == sizeof(nintendo_ext_font)) return true;
        return address && std::ranges::any_of(fonts_, [=](const auto &font) {
            return font.address == address && font.size == bytes;
        });
    }

private:
    static SharedFontData open_font(const std::filesystem::path &path, uint32_t type)
    {
        const auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return {};
        LARGE_INTEGER size{};
        auto section = GetFileSizeEx(file, &size) && size.QuadPart >= 12
            ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
        CloseHandle(file);
        if (!section) return {};
        const void *bytes = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(section);
        if (!bytes) return {};
        const auto tag = std::string_view(static_cast<const char *>(bytes), 4);
        if (tag != "ttcf" && tag != "OTTO" && tag != std::string_view("\0\1\0\0", 4)) {
            UnmapViewOfFile(bytes);
            return {};
        }
        return {type, 0, bytes, static_cast<uint64_t>(size.QuadPart)};
    }

    std::array<SharedFontData, count> fonts_{};
    bool checked_ = false;
};

class Invocation {
public:
    Invocation(std::span<NsoModule *const> modules, ThreadSlots &slots, AddressSpace &memory, uint64_t tick_hz)
        : modules_(modules), slots_(slots), memory_(memory), clock_(tick_hz),
          locked_pages_(memory.full().size / page_size)
    {
        for (const auto *module : modules_)
            for (const auto &region : module->regions()) module_bytes_ += region.size;
    }
    ~Invocation();
    uint64_t run(bool game);
    LONG handle(EXCEPTION_POINTERS &exception) noexcept;
    uint32_t clock_snapshot(uint8_t *out) const noexcept { return clock_.snapshot(out); }
    static unsigned guest_get_shared_fonts(int *count, SharedFontData *out, int capacity, uint64_t language) noexcept;
    static unsigned guest_font_load_state(uint32_t type) noexcept;
    static const void *guest_font_address(uint32_t type) noexcept;
    static uint64_t guest_font_size(uint32_t type) noexcept;
    static const void *guest_decode_font(const void *address, uint32_t size) noexcept;
    static uint32_t guest_get_display_vsync_event(void *event, void *display) noexcept;
    static bool attach_readable_event(void *event, HANDLE native, int clear_mode) noexcept;
    uint32_t primary_npad_id() noexcept
    {
        uint32_t count, id;
        if (!ipc_.input().controller_support(1, 1, true, count, id)) return id;
        const auto *mode = std::getenv("DM_OPMODE");
        return mode && std::strcmp(mode, "1") == 0 ? 0u : 0x20u;
    }
    static void guest_nfp_availability_event(void *event) noexcept;
    static uint32_t guest_controller_support(uint32_t *result, const int8_t *arguments) noexcept;
    bool accessible(uint64_t address, uint64_t size, bool write) noexcept
    {
        const std::lock_guard lock(svc_lock_);
        return guest_memory_access(address, size, write);
    }
    bool linear_unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept
    {
        const std::lock_guard lock(svc_lock_);
        return memory_.linear_unchanged(address, size, ticket);
    }
    void location(const char *label, uint64_t address) const noexcept { print_location(label, address); }
    uint64_t symbol(std::string_view name) const noexcept;
    uint64_t data_symbol(std::string_view name) const noexcept;
    unsigned present_interval(unsigned requested) noexcept { return modules_.front()->present_interval(requested); }
    void record_presented_frame() noexcept { modules_.front()->record_presented_frame(); }

private:
    struct WaitCancellation { bool pending = false, waiting = false; };
    struct Worker {
        Invocation *invocation = nullptr;
        uint64_t entry = 0, argument = 0;
        uint64_t stack_commit = default_thread_stack;
        uint32_t handle = 0, id = 0, priority = 0, core = 0;
        uint64_t core_mask = 1;
        bool open = true;
        HANDLE native = nullptr, finished = nullptr;
        WaitCancellation cancellation;
        ThreadSlots::State slots;
        ~Worker() { if (native) CloseHandle(native); if (finished) CloseHandle(finished); }
    };
    static DWORD WINAPI worker_main(void *argument) noexcept;
    uint64_t create_thread(uint64_t *registers) noexcept;
    SharedFontData shared_font(uint32_t type) noexcept;
    uint64_t start_thread(uint32_t handle) noexcept;
    Worker *get_worker(uint32_t handle) const noexcept;
    HANDLE waitable_handle(uint32_t handle) noexcept;
    uint64_t cancel_synchronization(uint32_t handle) noexcept;
    uint64_t close_handle(uint32_t handle) noexcept;
    uint64_t create_transfer_memory(uint64_t *registers) noexcept;
    uint64_t get_thread_info(uint32_t handle, uint32_t which, uint64_t &value) const noexcept;
    uint64_t set_thread_priority(uint32_t handle, uint32_t priority) noexcept;
    uint64_t set_thread_core_mask(uint32_t handle, int32_t core, uint64_t mask) noexcept;
    void apply_core_mask(HANDLE thread, uint64_t mask, const Worker *worker = nullptr) const noexcept;
    void svc(uint32_t number, uint64_t *regs, uint64_t caller) noexcept;
    void observe(uint32_t argument, uint64_t *regs) noexcept;
    void break_guest(const CONTEXT &context) const noexcept;
    uint64_t query_memory(uint64_t destination, uint64_t address) const noexcept;
    uint64_t set_memory_permission(uint64_t address, uint64_t size, uint64_t permission) noexcept;
    uint64_t set_memory_attribute(uint64_t address, uint64_t size, uint32_t mask, uint32_t value) noexcept;
    bool mutable_memory(uint64_t address, uint64_t size) const noexcept;
    bool borrowed_memory(uint64_t address, uint64_t size) const noexcept;
    uint64_t map_physical(uint64_t address, uint64_t size, bool commit) noexcept;
    bool guest_memory_access(uint64_t address, uint64_t size, bool write = true) const noexcept;
    uint64_t wait_synchronization(uint64_t *registers) noexcept;
    uint64_t map_stack(uint64_t destination, uint64_t source, uint64_t size) noexcept;
    uint64_t unmap_stack(uint64_t destination, uint64_t source, uint64_t size) noexcept;
    size_t page_index(uint64_t address) const noexcept { return (address - memory_.full().address) / page_size; }
    GuestRegion stack() const noexcept;
    uint64_t map_shared_memory(uint64_t handle, uint64_t address, uint64_t size, uint64_t permission) noexcept;
    uint64_t unmap_shared_memory(uint64_t handle, uint64_t address, uint64_t size) noexcept;
    uint64_t connect_port(uint64_t name, uint64_t &handle) noexcept;
    uint64_t require_export(std::string_view name) const;
    void boot();
    void print_location(const char *label, uint64_t address) const noexcept;
    void print_backtrace(const CONTEXT &context) const noexcept;
    void sample_thread(HANDLE thread, uint32_t guest_handle) const noexcept;
    static DWORD WINAPI watch_main(void *argument) noexcept;
    void unsupported(uint32_t number) noexcept;
    const std::span<NsoModule *const> modules_;
    ThreadSlots &slots_;
    AddressSpace &memory_;
    GuestClock clock_;
    std::vector<bool> locked_pages_;
    std::map<uint64_t, uint64_t> address_regions_;
    HorizonIpc ipc_;
    WindowsFonts fonts_;
    uint64_t module_bytes_ = 0;
    std::array<GuestRegion, 32> shared_mappings_{};
    struct StackAlias { GuestRegion view{}; uint64_t source = 0; };
    std::array<StackAlias, 256> stack_aliases_{};
    struct Transfer { uint64_t address = 0, size = 0; uint32_t handle = 0; };
    std::array<Transfer, 64> transfers_{};
    uint32_t next_transfer_handle_ = transfer_handle_base;
    std::array<std::unique_ptr<Worker>, 96> workers_{};
    std::mutex svc_lock_;
    Arbitration arbitration_;
    uint32_t next_worker_id_ = main_thread_id + 1;
    uint32_t next_worker_handle_ = main_thread_handle + 1;
    uint32_t main_core_ = 0;
    uint32_t main_priority_ = main_thread_priority;
    uint64_t main_core_mask_ = 1;
    HANDLE watch_stop_ = nullptr, watch_thread_ = nullptr, main_native_ = nullptr;
    WaitCancellation main_cancellation_;
    alignas(page_size) std::array<std::byte, page_size> exception_context_{};
    const bool short_sleeps_ = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"DM_HORIZON_SHORT_SLEEPS", value, 2) == 1 && value[0] == L'1';
    }();
    const bool poll_yields_ = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"DM_HORIZON_POLL_YIELDS", value, 2) == 1 && value[0] == L'1';
    }();
    const bool progress_yields_ = poll_yields_ || [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"DM_HORIZON_PROGRESS_YIELDS", value, 2) == 1 && value[0] == L'1';
    }();
    const bool trace_svc_ = GetEnvironmentVariableW(L"DM_SVC", nullptr, 0) != 0;
    static constexpr uint32_t no_unsupported_svc = UINT32_MAX;
    std::atomic<uint32_t> unsupported_svc_{no_unsupported_svc};
};

thread_local Invocation *active;

// The SDK's shared-memory fast path can succeed with a zero user clock
// without sending ISystemClock::GetCurrentTime. Match the Android HLE.
uint32_t standard_user_time(int64_t *out) noexcept
{
    if (!active || !windows_guest_writable(reinterpret_cast<uint64_t>(out), sizeof(*out))) return 0xcc01;
    const auto seconds = std::time(nullptr);
    if (seconds == -1) return 0xcc01;
    std::memcpy(out, &seconds, sizeof(seconds));
    return 0;
}

uint32_t local_calendar(void *date, void *info, const std::time_t *input) noexcept
{
    if (!active || !windows_guest_readable(reinterpret_cast<uint64_t>(input), sizeof(*input)) ||
        (date && !windows_guest_writable(reinterpret_cast<uint64_t>(date), 8)) ||
        (info && !windows_guest_writable(reinterpret_cast<uint64_t>(info), 24))) return 0xcc01;
    std::time_t seconds;
    std::memcpy(&seconds, input, sizeof(seconds));
    std::tm local{};
    if (localtime_s(&local, &seconds)) return 0xcc01;
    if (date) {
        const uint16_t year = local.tm_year + 1900;
        const uint8_t fields[] = {uint8_t(year), uint8_t(year >> 8), uint8_t(local.tm_mon + 1),
                                  uint8_t(local.tm_mday), uint8_t(local.tm_hour), uint8_t(local.tm_min),
                                  uint8_t(local.tm_sec), 0};
        std::memcpy(date, fields, sizeof(fields));
    }
    if (info) {
        struct AdditionalInfo {
            int32_t weekday, year_day;
            char zone[8];
            int32_t dst, offset;
        } extra{local.tm_wday, local.tm_yday, "UTC", local.tm_isdst > 0, 0};
        static_assert(sizeof(extra) == 24);
        extra.offset = int32_t(_mkgmtime64(&local) - seconds);
        if (extra.offset) {
            const int minutes = std::abs(extra.offset / 60);
            std::snprintf(extra.zone, sizeof(extra.zone), "%c%02d%02d",
                          extra.offset < 0 ? '-' : '+', minutes / 60, minutes % 60);
        }
        std::memcpy(info, &extra, sizeof(extra));
    }
    return 0;
}

uint32_t standard_snapshot(uint8_t *out) noexcept
{
    if (!active || !windows_guest_writable(reinterpret_cast<uint64_t>(out), 0xd0)) return 0xcc01;
    return active->clock_snapshot(out);
}

uint64_t snapshot_seconds(const uint8_t *snapshot, size_t offset) noexcept
{
    uint64_t value;
    std::memcpy(&value, snapshot + offset, sizeof(value));
    return value;
}

bool snapshot_span(uint64_t *out, const uint8_t *a, const uint8_t *b) noexcept
{
    size_t offset = 0x90;
    if (std::memcmp(a + 0x98, b + 0x98, 16)) {
        offset = 0x48;
        if (!snapshot_seconds(a, offset) || !snapshot_seconds(b, offset)) return false;
    }
    *out = (snapshot_seconds(b, offset) - snapshot_seconds(a, offset)) * 1000000000;
    return true;
}

uint64_t snapshot_user_change(const uint8_t *a, const uint8_t *b) noexcept
{
    if (std::memcmp(a + 0x10, b + 0x10, 16) || (a[0xcc] && b[0xcc])) return 0;
    return (snapshot_seconds(b, 0) - snapshot_seconds(a, 0)) * 1000000000;
}
thread_local uint32_t current_guest_handle = main_thread_handle;
struct GuestTiming {
    bool enabled = GetEnvironmentVariableW(L"DM_HORIZON_TIMING", nullptr, 0) != 0;
    bool hitches = enabled && GetEnvironmentVariableW(L"DM_D3D12_HITCH_TIMING", nullptr, 0) != 0;
    int64_t last_present = 0, last_wait = 0, last_other = 0;
    ULONG64 last_cycles = 0;
    bool address_waits = GetEnvironmentVariableW(L"DM_HORIZON_ADDRESS_WAIT_TIMING", nullptr, 0) != 0;
    bool wait_chain = enabled && GetEnvironmentVariableW(L"DM_HORIZON_WAIT_CHAIN", nullptr, 0) != 0;
    bool trace_work = wait_chain && GetEnvironmentVariableW(L"DM_HORIZON_WAIT_WORK", nullptr, 0) != 0;
    int64_t work_start = 0;
    ULONG64 work_cycles = 0;
    uint32_t previous_svc = 0;
    bool presenting = false;
    unsigned frames = 0;
    unsigned mutex_spins = 0, mutex_spin_hits = 0;
    uint64_t presentation = 0;
    uint64_t cpu = 0;
    uint64_t counter_gates = 0;
    std::array<uint32_t, 64> calls{};
    std::array<int64_t, 64> time{};
    int64_t arb_service_lock = 0, arb_validation = 0;
    int64_t mutex_service_lock = 0, mutex_validation = 0;
    DWORD signal_thread = 0;
    std::unique_ptr<void, decltype(&CloseHandle)> signal_handle{nullptr, CloseHandle};
};
thread_local GuestTiming guest_timing;

// As in hle_thread.c's thr_yield, a loop advancing through a batch can
// change x19..x28 on each yield. A two-site poll can alternate A/B/A.
struct YieldHistory {
    std::array<uint64_t, 10> last{}, older{};
    unsigned count = 0;

    constexpr bool advancing(const uint64_t *regs) noexcept
    {
        std::array<uint64_t, 10> current{};
        std::copy_n(regs + 19, current.size(), current.begin());
        const bool moved = count && current != last && (count == 1 || current != older);
        older = last;
        last = current;
        if (count < 2) ++count;
        return moved;
    }

    int64_t poll_start = -1;

    constexpr bool short_poll(int64_t now, int64_t limit) noexcept
    {
        if (poll_start < 0) poll_start = now;
        return now - poll_start < limit;
    }

    constexpr void reset() noexcept { count = 0; poll_start = -1; }
};

static_assert([] {
    YieldHistory history;
    uint64_t regs[29]{};
    if (history.advancing(regs) || history.advancing(regs)) return false;
    regs[19] = 1;
    if (!history.advancing(regs)) return false;
    regs[19] = 0;
    if (history.advancing(regs)) return false;
    regs[28] = 2;
    if (!history.advancing(regs)) return false;
    history.reset();
    regs[28] = 3;
    if (history.advancing(regs) || !history.short_poll(0, 50) ||
        !history.short_poll(49, 50) || history.short_poll(50, 50) || history.short_poll(100, 50)) return false;
    history.reset();
    return history.short_poll(101, 50);
}());

thread_local YieldHistory yield_history;

// Use one QPC time base across guest threads. Only the presenting thread
// assigns a frame number. A producer's wait may straddle that frame boundary.
void trace_wait_chain(const char *operation, int64_t start, int64_t signal, int64_t end,
                      uint32_t producer, int64_t requested_ns = 0) noexcept
{
    static const int64_t frequency = [] {
        LARGE_INTEGER value;
        QueryPerformanceFrequency(&value);
        return value.QuadPart;
    }();
    if ((end - start) < frequency / 1000) return;
    std::printf("[timing] Wait chain %s thread %u frame %llu start %lld signal %lld end %lld producer %u Hz %lld requested %lld ns\n",
                operation, current_guest_handle, static_cast<unsigned long long>(guest_timing.presentation),
                static_cast<long long>(start), static_cast<long long>(signal), static_cast<long long>(end),
                producer, static_cast<long long>(frequency), static_cast<long long>(requested_ns));
}

struct SvcTiming {
    LARGE_INTEGER start{};
    uint32_t number;
    LARGE_INTEGER entered{};
    explicit SvcTiming(uint32_t svc) : number(svc)
    {
        if ((guest_timing.presenting || guest_timing.wait_chain) &&
            number < guest_timing.calls.size()) QueryPerformanceCounter(&start);
    }
    ~SvcTiming()
    {
        if (!start.QuadPart) return;
        LARGE_INTEGER end;
        QueryPerformanceCounter(&end);
        if (guest_timing.wait_chain && entered.QuadPart) {
            trace_wait_chain("service-lock", start.QuadPart, 0, entered.QuadPart, 0);
            // SleepThread and WaitForAddress have their own producer records.
            if (number != 0x0b && number != 0x34) {
                char operation[16];
                std::snprintf(operation, sizeof(operation), "svc-%02x", number);
                trace_wait_chain(operation, entered.QuadPart, 0, end.QuadPart, 0);
            }
        }
        if (guest_timing.trace_work) {
            auto &t = guest_timing;
            t.previous_svc = number;
            t.work_cycles = 0;
            QueryThreadCycleTime(GetCurrentThread(), &t.work_cycles);
            LARGE_INTEGER stamp;
            QueryPerformanceCounter(&stamp);
            t.work_start = stamp.QuadPart;
        }
        ++guest_timing.calls[number];
        guest_timing.time[number] += end.QuadPart - start.QuadPart;
    }
};
thread_local const NsoModule *gate_module;
thread_local uint64_t gate_site;

LONG CALLBACK guest_breakpoint(EXCEPTION_POINTERS *exception)
{
    return active ? active->handle(*exception) : EXCEPTION_CONTINUE_SEARCH;
}

using AttachSystemEvent = void (*)(void *, uint32_t, bool, int);
constexpr char attach_event_symbol[] = "nnosAttachReadableHandleToSystemEvent";

uint32_t Invocation::guest_get_display_vsync_event(void *event, void *) noexcept
{
    const auto attach = reinterpret_cast<AttachSystemEvent>(active->symbol(attach_event_symbol));
    if (!attach) return result_not_implemented;
    uint32_t handle;
    {
        const std::lock_guard lock(active->svc_lock_);
        handle = active->ipc_.copy_vsync_event();
    }
    if (!handle) return result_out_of_memory;
    // Let the SDK initialize its own SystemEvent with an owned auto-clear handle.
    attach(event, handle, true, 1);
    return 0;
}

bool Invocation::attach_readable_event(void *event, HANDLE native, int clear_mode) noexcept
{
    const auto attach = reinterpret_cast<AttachSystemEvent>(active->symbol(attach_event_symbol));
    if (!attach) return false;
    uint32_t handle;
    {
        const std::lock_guard lock(active->svc_lock_);
        handle = active->ipc_.copy_event(native);
    }
    if (!handle) return false;
    attach(event, handle, true, clear_mode);
    return true;
}

void Invocation::guest_nfp_availability_event(void *event) noexcept
{
    const auto attach = reinterpret_cast<AttachSystemEvent>(active->symbol(attach_event_symbol));
    uint32_t handle = 0;
    if (attach) {
        const std::lock_guard lock(active->svc_lock_);
        handle = active->ipc_.create_event();
    }
    if (!handle) {
        std::fputs("[RED] Cannot create the NFC availability event\n", stderr);
        std::_Exit(42);
    }
    // The host has no NFC device to generate an availability change.
    attach(event, handle, true, 0);
}

std::atomic<bool> nfp_initialized{false};
std::atomic<bool> nfc_initialized{false};

void initialize_nfp() noexcept { nfp_initialized.store(true); }
void finalize_nfp() noexcept { nfp_initialized.store(false); }
uint32_t nfp_state() noexcept { return nfp_initialized.load(); }

void initialize_nfc() noexcept { nfc_initialized.store(true); }
void finalize_nfc() noexcept { nfc_initialized.store(false); }
uint32_t nfc_state() noexcept { return nfc_initialized.load(); }
uint32_t nfc_enabled() noexcept { return 0; }

uint32_t Invocation::guest_controller_support(uint32_t *result, const int8_t *arguments) noexcept
{
    // ControllerSupportArg starts with the player limits and the single-mode flag.
    // The Windows host can use the current keyboard and controller assignments.
    if (!active->accessible(reinterpret_cast<uint64_t>(arguments), 6, false) ||
        (result && !active->accessible(reinterpret_cast<uint64_t>(result), 2 * sizeof(*result), true)))
        return 0xcc01;
    uint32_t count, selected;
    const auto status = active->ipc_.input().controller_support(arguments[0], arguments[1], arguments[5] != 0,
                                                                count, selected);
    if (result) {
        result[0] = count;
        result[1] = selected;
    }
    return status;
}

uint32_t list_nfp_devices(void *, int *count, int maximum) noexcept
{
    if (maximum < 0 || !windows_guest_writable(reinterpret_cast<uint64_t>(count), sizeof(*count)))
        return 0xcc01;
    *count = 0;
    return 0;
}

SharedFontData Invocation::shared_font(uint32_t type) noexcept
{
    if (type >= WindowsFonts::count) return {};
    try {
        const std::lock_guard lock(svc_lock_);
        fonts_.available();
        return fonts_.font(type);
    } catch (const std::exception &) {
        return {};
    }
}

unsigned Invocation::guest_font_load_state(uint32_t type) noexcept
{
    return active->shared_font(type).address ? 1 : 0;
}

const void *Invocation::guest_font_address(uint32_t type) noexcept { return active->shared_font(type).address; }
uint64_t Invocation::guest_font_size(uint32_t type) noexcept { return active->shared_font(type).size; }

constexpr char decode_font_symbol[] = "_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvj";

const void *Invocation::guest_decode_font(const void *address, uint32_t size) noexcept
{
    {
        const std::lock_guard lock(active->svc_lock_);
        // Host shared fonts are already decoded and have no BFTTF header.
        if (active->fonts_.owns(address, size)) return address;
    }
    const auto decode = reinterpret_cast<const void *(*)(const void *, uint32_t)>(active->symbol(decode_font_symbol));
    return decode ? decode(address, size) : nullptr;
}

unsigned Invocation::guest_get_shared_fonts(int *count, SharedFontData *out, int capacity, uint64_t) noexcept
{
    if (!active || !count || capacity < 0) return 0;
    const std::lock_guard lock(active->svc_lock_);
    const int total = static_cast<int>(WindowsFonts::count);
    const int written = std::min(capacity, total);
    if (!active->guest_memory_access(reinterpret_cast<uint64_t>(count), sizeof(*count)) ||
        (written && !active->guest_memory_access(reinterpret_cast<uint64_t>(out), written * sizeof(*out)))) return 0;
    try {
        if (active->fonts_.available()) {
            for (int i = 0; i < written; ++i) out[i] = active->fonts_.font(i);
            *count = total;
            return 1;
        }
    } catch (const std::bad_alloc &) {
        std::fputs("[RED] Cannot allocate Windows shared fonts\n", stderr);
    }
    *count = 0;
    return 0;
}

class ExceptionHandler {
public:
    explicit ExceptionHandler(Invocation *invocation)
    {
        if (active) throw std::runtime_error("Nested Windows NSO invocation");
        handle_ = AddVectoredExceptionHandler(1, guest_breakpoint);
        if (!handle_) fail("Install Windows NSO exception handler");
        active = invocation;
    }

    ~ExceptionHandler()
    {
        active = nullptr;
        RemoveVectoredExceptionHandler(handle_);
    }

private:
    PVOID handle_;
};

uint64_t Invocation::run(bool game)
{
    ExceptionHandler handler(this);
    const auto process = GetCurrentProcess();
    const bool watch = game && GetEnvironmentVariableW(L"DM_HORIZON_WATCH", nullptr, 0);
    const DWORD thread_access = THREAD_SET_CONTEXT | (watch ? THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT : 0);
    if (!DuplicateHandle(process, GetCurrentThread(), process, &main_native_, thread_access, FALSE, 0))
        fail("Open Windows guest main thread");
    if (watch) {
        watch_stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!watch_stop_) fail("Initialize Windows guest watchdog");
        watch_thread_ = CreateThread(nullptr, 0, watch_main, this, 0, nullptr);
        if (!watch_thread_) fail("Start Windows guest watchdog");
    }
    uint64_t result = 0;
    if (game) boot();
    else {
        for (const auto *module : modules_ | std::views::reverse) module->initialize();
        result = reinterpret_cast<uint64_t (*)()>(modules_.front()->entry())();
    }
    if (const auto unsupported = unsupported_svc_.load(); unsupported != no_unsupported_svc) {
        char error[92];
        std::snprintf(error, sizeof(error), "Unimplemented Windows Horizon SVC or gate %#x", unsupported);
        throw std::runtime_error(error);
    }
    return result;
}

Invocation::~Invocation()
{
    if (watch_thread_) {
        SetEvent(watch_stop_);
        WaitForSingleObject(watch_thread_, INFINITE);
        CloseHandle(watch_thread_);
    }
    if (main_native_) CloseHandle(main_native_);
    if (watch_stop_) CloseHandle(watch_stop_);
    // The standalone game process owns its guest threads for its lifetime.
    // Module tests join any workers they start before returning their result.
    for (const auto &thread : workers_)
        if (thread && thread->native) WaitForSingleObject(thread->native, INFINITE);
}

DWORD WINAPI Invocation::worker_main(void *argument) noexcept
{
    auto *worker = static_cast<Worker *>(argument);
    auto &host = *worker->invocation;
    if (!host.slots_.attach(worker->slots, worker->id)) std::_Exit(42);
    active = &host;
    current_guest_handle = worker->handle;
    {
        const std::lock_guard lock(host.svc_lock_);
        host.apply_core_mask(GetCurrentThread(), worker->core_mask, worker);
    }
    // A Windows-managed stack gives native system calls and exception dispatch
    // their required space even when the SDK has reserved a one-page stack.
    reinterpret_cast<void (*)(uint64_t)>(worker->entry)(worker->argument);
    SetEvent(worker->finished);
    return 0;
}

Invocation::Worker *Invocation::get_worker(uint32_t handle) const noexcept
{
    if (handle == current_thread_handle) handle = current_guest_handle;
    for (const auto &worker : workers_)
        if (worker && worker->open && worker->handle == handle) return worker.get();
    return nullptr;
}

uint64_t Invocation::create_thread(uint64_t *r) noexcept
{
    const auto entry = r[1], argument = r[2], stack_top = r[3];
    const auto priority = static_cast<uint32_t>(r[4]), core = static_cast<uint32_t>(r[5]);
    if ((stack_top & 15) || !stack_top || priority > 63 || (core >= 3 && core != 0xfffffffe)) return 0x1c01;
    if (std::ranges::none_of(modules_, [=](const auto *module) { return module->code_offset(entry).has_value(); }) ||
        !guest_memory_access(stack_top - 1, 1)) return result_invalid_address;
    for (auto &slot : workers_) {
        if (slot && (slot->open || (slot->native && WaitForSingleObject(slot->native, 0) != WAIT_OBJECT_0))) continue;
        auto worker = std::unique_ptr<Worker>(new (std::nothrow) Worker);
        if (!worker) return result_out_of_memory;
        worker->finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!worker->finished) return result_out_of_memory;
        worker->invocation = this;
        worker->entry = entry;
        worker->argument = argument;
        // The SDK already mapped an alias for this stack. Commit at least
        // that much on the native thread so an unprobed guest frame can use it.
        const auto stack = std::ranges::find_if(stack_aliases_, [=](const auto &alias) {
            return alias.view.contains(stack_top - 1);
        });
        if (stack != stack_aliases_.end())
            worker->stack_commit = std::max(stack->view.size, host_thread_stack_minimum);
        worker->handle = next_worker_handle_++;
        worker->id = next_worker_id_++;
        worker->priority = priority;
        worker->core = core == 0xfffffffe ? 0 : core;
        worker->core_mask = uint64_t{1} << worker->core;
        r[1] = worker->handle;
        slot = std::move(worker);
        return 0;
    }
    return result_out_of_memory;
}

uint64_t Invocation::start_thread(uint32_t handle) noexcept
{
    auto *worker = get_worker(handle);
    if (!worker) return result_invalid_handle;
    if (worker->native) return result_invalid_memory;
    worker->native = CreateThread(nullptr, worker->stack_commit, worker_main, worker, 0, nullptr);
    return worker->native ? 0 : result_out_of_memory;
}

HANDLE Invocation::waitable_handle(uint32_t handle) noexcept
{
    if (const auto *worker = get_worker(handle)) return worker->finished;
    return ipc_.wait_handle(handle);
}

uint64_t Invocation::close_handle(uint32_t handle) noexcept
{
    if (auto *worker = get_worker(handle)) {
        if (handle == current_thread_handle) return result_invalid_handle;
        worker->open = false;
        return 0;
    }
    if (handle >= transfer_handle_base) {
        auto slot = std::ranges::find_if(transfers_, [=](const auto &item) { return item.handle == handle; });
        if (slot == transfers_.end()) return result_invalid_handle;
        DWORD previous;
        if (!memory_.protect(slot->address, slot->size, PAGE_READWRITE, previous))
            return result_invalid_memory;
        *slot = {};
        return 0;
    }
    return ipc_.close(handle);
}

uint64_t Invocation::create_transfer_memory(uint64_t *r) noexcept
{
    const auto address = r[1], size = r[2], permission = r[3];
    if (address % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    if (permission != 0 && permission != 1 && permission != 3) return result_invalid_permission;
    if (!mutable_memory(address, size) || !guest_memory_access(address, size)) return result_invalid_memory;
    const auto first = locked_pages_.cbegin() + page_index(address);
    if (std::find(first, first + size / page_size, true) != first + size / page_size) return result_invalid_memory;
    auto slot = std::ranges::find_if(transfers_, [](const auto &item) { return !item.handle; });
    if (slot == transfers_.end() || next_transfer_handle_ >= 0x80000000) return result_out_of_memory;
    const DWORD protection = permission == 0 ? PAGE_NOACCESS : permission == 1 ? PAGE_READONLY : PAGE_READWRITE;
    DWORD previous;
    if (!memory_.protect(address, size, protection, previous)) return result_invalid_memory;
    *slot = {address, size, next_transfer_handle_++};
    r[1] = slot->handle;
    return 0;
}

uint64_t Invocation::get_thread_info(uint32_t handle, uint32_t which, uint64_t &value) const noexcept
{
    if (handle == current_thread_handle) handle = current_guest_handle;
    if (const auto *worker = get_worker(handle)) {
        value = which == 0 ? worker->priority : which == 1 ? worker->core : which == 2 ? worker->id : worker->core_mask;
        return 0;
    }
    if (!is_main_thread(handle)) return result_invalid_handle;
    value = which == 0 ? main_priority_ : which == 1 ? main_core_ : which == 2 ? main_thread_id : main_core_mask_;
    return 0;
}

uint64_t Invocation::set_thread_priority(uint32_t handle, uint32_t priority) noexcept
{
    if (handle == current_thread_handle) handle = current_guest_handle;
    auto *worker = get_worker(handle);
    if (!worker && handle != main_thread_handle) return result_invalid_handle;
    if (priority > 63) return result_invalid_priority;
    (worker ? worker->priority : main_priority_) = priority;
    return 0;
}

void Invocation::apply_core_mask(HANDLE thread, uint64_t mask, const Worker *worker) const noexcept
{
    DWORD_PTR available, system;
    if (!thread || !GetProcessAffinityMask(GetCurrentProcess(), &available, &system)) return;
    static const auto classes = [] {
        std::array<unsigned, sizeof(DWORD_PTR) * 8> result{};
        GROUP_AFFINITY group{};
        DWORD size = 0;
        if (!GetThreadGroupAffinity(GetCurrentThread(), &group)) return result;
        GetSystemCpuSetInformation(nullptr, 0, &size, GetCurrentProcess(), 0);
        if (!size) return result;
        const std::unique_ptr<std::byte[]> data(new (std::nothrow) std::byte[size]);
        if (!data || !GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(data.get()),
                                                  size, &size, GetCurrentProcess(), 0))
            return result;
        for (size_t offset = 0; size - offset >= sizeof(DWORD) * 2;) {
            const auto &entry = *reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(data.get() + offset);
            if (entry.Size < sizeof(DWORD) * 2 || entry.Size > size - offset) break;
            if (entry.Type == CpuSetInformation && entry.Size >= sizeof(entry) &&
                entry.CpuSet.Group == group.Group && entry.CpuSet.LogicalProcessorIndex < result.size())
                result[entry.CpuSet.LogicalProcessorIndex] = 1u + entry.CpuSet.EfficiencyClass;
            offset += entry.Size;
        }
        return result;
    }();
    const auto enabled = [](const wchar_t *name) {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(name, value, 2) == 1 && value[0] == L'1';
    };
    static const bool worker_spare = enabled(L"DM_HORIZON_WORKER_SPARE");
    static const bool main_spare = enabled(L"DM_HORIZON_MAIN_SPARE");
    static const bool worker_pool = enabled(L"DM_HORIZON_WORKER_POOL");
    static const bool main_pool = enabled(L"DM_HORIZON_MAIN_POOL");
    const bool spare = worker ? worker_spare : main_spare;
    const auto allowed = available;
    DWORD_PTR selected = 0;
    unsigned preferred = 0;
    for (unsigned core = 0; core < (spare ? 4u : 3u) && available; ++core) {
        // Keep Horizon's virtual mask while mapping its cores onto the fastest
        // allowed host CPUs. Windows numbering can put efficiency cores first.
        unsigned host_core = std::countr_zero(available);
        for (DWORD_PTR remaining = available & (available - 1); remaining; remaining &= remaining - 1) {
            const unsigned id = std::countr_zero(remaining);
            if (classes[id] > classes[host_core]) host_core = id;
        }
        if (core == 3) {
            // A single spare can itself become a bottleneck during fan-out.
            // Keep the virtual mask and ideal processor. Only add permitted
            // processors in the same reported class as the preferred one.
            if ((worker ? worker_pool : main_pool) && selected && classes[preferred] &&
                classes[host_core] == classes[preferred]) {
                auto pool = selected;
                for (auto rest = allowed; rest; rest &= rest - 1) {
                    const unsigned id = std::countr_zero(rest);
                    if (classes[id] == classes[preferred]) pool |= DWORD_PTR{1} << id;
                }
                if (SetThreadAffinityMask(thread, pool)) {
                    SetThreadIdealProcessor(thread, preferred);
                    static std::atomic_flag worker_reported{}, main_reported{};
                    auto &reported = worker ? worker_reported : main_reported;
                    if (guest_timing.enabled && !reported.test_and_set())
                        std::printf("[timing] %s processor pool %#llx, first preferred processor %u\n",
                                    worker ? "Worker" : "Main", static_cast<unsigned long long>(pool), preferred);
                    return;
                }
            }
            // Let the guest thread run while its preferred core is busy. Keep the
            // virtual mask intact and never borrow a slower class of CPU.
            if (selected && classes[host_core] && classes[host_core] == classes[preferred] &&
                SetThreadAffinityMask(thread, selected | (DWORD_PTR{1} << host_core))) {
                SetThreadIdealProcessor(thread, preferred);
                static std::atomic_flag worker_reported{}, main_reported{};
                auto &reported = worker ? worker_reported : main_reported;
                if (guest_timing.enabled && !reported.test_and_set())
                    std::printf("[timing] %s spare processor %u, first preferred processor %u\n",
                                worker ? "Worker" : "Main", host_core, preferred);
                return;
            }
            break;
        }
        if (mask & (uint64_t{1} << core)) {
            selected |= DWORD_PTR{1} << host_core;
            if ((worker ? worker->core : main_core_) == core) preferred = host_core;
        }
        available &= ~(DWORD_PTR{1} << host_core);
    }
    if (selected) SetThreadAffinityMask(thread, selected);
}

uint64_t Invocation::set_thread_core_mask(uint32_t handle, int32_t core, uint64_t mask) noexcept
{
    if (handle == current_thread_handle) handle = current_guest_handle;
    auto *worker = get_worker(handle);
    if (!worker && handle != main_thread_handle) return result_invalid_handle;
    if (core < -3 || core >= 3 || (core != -2 && (!mask || mask & ~uint64_t{7}))) return 0x1c01;
    if (core == -2) {
        core = 0;
        mask = 1;
    }
    auto &ideal = worker ? worker->core : main_core_;
    if (core >= 0) ideal = static_cast<uint32_t>(core);
    if (!(mask & (uint64_t{1} << ideal))) ideal = std::countr_zero(mask);
    auto &stored = worker ? worker->core_mask : main_core_mask_;
    stored = mask;
    if (worker) apply_core_mask(worker->native, mask, worker);
    else if (current_guest_handle == handle) apply_core_mask(GetCurrentThread(), mask);
    return 0;
}

uint64_t Invocation::symbol(std::string_view name) const noexcept
{
    for (const auto *module : modules_) {
        const auto address = module->export_address(name);
        if (address && module->code_offset(address)) return address;
    }
    return 0;
}

uint64_t Invocation::data_symbol(std::string_view name) const noexcept
{
    for (const auto *module : modules_) {
        const auto address = module->export_address(name);
        if (address && !module->code_offset(address) &&
            std::ranges::any_of(module->regions(), [address](const auto &region) { return region.contains(address, 1); }))
            return address;
    }
    return 0;
}

uint64_t Invocation::require_export(std::string_view name) const
{
    if (const auto address = symbol(name)) return address;
    throw std::runtime_error("Missing guest SDK entry point: " + std::string(name));
}

void Invocation::boot()
{
    // Follow nn::init::Start's ordering in dm/host/main.c. The Windows
    // rewriter's gate table stays active across SDK calls and constructors.
    const auto call = [&](const char *symbol) {
        std::printf(">>> %s\n", symbol);
        std::fflush(stdout);
        reinterpret_cast<void (*)()>(require_export(symbol))();
    };
    call("_init_libc0");
    std::puts(">>> nnosInitialize");
    std::fflush(stdout);
    reinterpret_cast<void (*)(uint32_t, void *)>(require_export("nnosInitialize"))(main_thread_handle, nullptr);
    call("_init_libc1");
    call("nninitInitializeSdkModule");
    char name[] = "game";
    char *args[] = {name, nullptr};
    reinterpret_cast<void (*)(int)>(require_export("_ZN2nn2os11SetHostArgcEi"))(1);
    reinterpret_cast<void (*)(char **)>(require_export("_ZN2nn2os11SetHostArgvEPPc"))(args);
    call("nninitStartup");
    call("_init_libc2");
    for (const auto *module : modules_) module->initialize();
    call("nnMain");
    const std::lock_guard lock(svc_lock_);
    if (std::ranges::any_of(workers_, [](const auto &worker) { return worker && worker->native; }))
        std::_Exit(unsupported_svc_ == no_unsupported_svc ? 0 : 42);
}

void Invocation::print_location(const char *label, uint64_t address) const noexcept
{
    for (const auto *module : modules_) {
        const auto offset = module->code_offset(address);
        if (!offset) continue;
        const auto name = module->name();
        std::fprintf(stderr, "%s %.*s%s%#llx ", label, static_cast<int>(name.size()), name.data(),
                     *offset < 0 ? "-" : "+", static_cast<unsigned long long>(*offset < 0 ? -*offset : *offset));
        return;
    }
    std::fprintf(stderr, "%s outside guest code ", label);
}

LONG Invocation::handle(EXCEPTION_POINTERS &exception) noexcept
{
    const auto &record = *exception.ExceptionRecord;
    auto &context = *exception.ContextRecord;
    if (record.ExceptionCode != EXCEPTION_BREAKPOINT) {
        if (std::ranges::any_of(modules_, [&](auto *module) { return module->code_offset(context.Pc).has_value(); })) {
            std::fprintf(stderr, "[RED] guest exception %#lx ", record.ExceptionCode);
            print_location("pc", context.Pc);
            print_location("lr", context.Lr);
            if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2)
                std::fprintf(stderr, "address %#llx ", static_cast<unsigned long long>(record.ExceptionInformation[1]));
            std::fprintf(stderr, "x0 %#llx x1 %#llx x2 %#llx\n",
                         static_cast<unsigned long long>(context.X[0]), static_cast<unsigned long long>(context.X[1]),
                         static_cast<unsigned long long>(context.X[2]));
            print_backtrace(context);
            std::fflush(stderr);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const auto pc = record.ExceptionAddress;
    const GuestGate *gate = nullptr;
    for (const auto *module : modules_)
        if ((gate = module->gate_at(pc))) {
            gate_module = module;
            gate_site = gate->original;
            break;
        }
    if (!gate) return EXCEPTION_CONTINUE_SEARCH;
    switch (gate->kind) {
    case GateKind::svc:
        if (gate->argument == 0x26) {
            break_guest(context);
        } else {
            if (trace_svc_)
                std::fprintf(stderr, "SVC %#x x0 %#llx x1 %#llx x2 %#llx x3 %#llx",
                             gate->argument, static_cast<unsigned long long>(context.X[0]),
                             static_cast<unsigned long long>(context.X[1]), static_cast<unsigned long long>(context.X[2]),
                             static_cast<unsigned long long>(context.X[3]));
            svc(gate->argument, context.X, context.Lr);
            if (trace_svc_)
                std::fprintf(stderr, " -> x0 %#llx x1 %#llx\n", static_cast<unsigned long long>(context.X[0]),
                             static_cast<unsigned long long>(context.X[1]));
        }
        break;
    case GateKind::counter:
        if (guest_timing.presenting) ++guest_timing.counter_gates;
        if (gate->argument == 18) slots_.set_x18(clock_.ticks());
        else if (gate->argument < 31) context.X[gate->argument] = clock_.ticks();
        break;
    case GateKind::spin: SwitchToThread(); break;
    case GateKind::observation: observe(gate->argument, context.X); break;
    }
    context.Pc = reinterpret_cast<uint64_t>(pc) + 4;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void Invocation::observe(uint32_t argument, uint64_t *r) noexcept
{
    // Observation IDs and the result register come from the NSO rewriter's
    // VammManager and StandardAllocator gates.
    enum { region_ask = 22, region_got, region_free, stdalloc_init };
    thread_local uint64_t requested_size = 0;
    const auto alias = memory_.alias();
    switch (argument & 0xff) {
    case region_ask:
        requested_size = r[2];
        return;
    case region_got: {
        const auto reg = argument >> 8;
        if (reg >= 31 || !requested_size || !alias.contains(r[reg], requested_size)) return;
        const std::lock_guard lock(svc_lock_);
        try {
            address_regions_.insert_or_assign(r[reg], requested_size);
        } catch (const std::bad_alloc &) {
            unsupported(0x10000 | argument);
        }
        return;
    }
    case region_free: {
        const std::lock_guard lock(svc_lock_);
        address_regions_.erase(r[1]);
        return;
    }
    case stdalloc_init: {
        if (r[1]) return; // The caller supplied storage and needs no alias reservation.
        const std::lock_guard lock(svc_lock_);
        uint64_t reach = 0x3e00000; // The SDK-wide node-area cut.
        for (const auto &[address, size] : address_regions_)
            reach = std::max(reach, address - alias.address + size);
        constexpr uint64_t headroom = 0x10000000, step = 0x2000000;
        const auto room = alias.size > reach + headroom ? (alias.size - reach - headroom) / step * step : 0;
        const auto cap = memory_.layout().stdalloc_cap ? memory_.layout().stdalloc_cap : room;
        if (cap) r[2] = std::min(r[2], cap);
        return;
    }
    default: unsupported(0x10000 | argument); return;
    }
}

bool accessible_pages(const GuestRegion &region, uint64_t address, uint64_t size, bool write = false) noexcept
{
    if (!region.contains(address, size)) return false;
    MEMORY_BASIC_INFORMATION protection;
    if (!VirtualQuery(reinterpret_cast<const void *>(address), &protection, sizeof(protection)) ||
        protection.State != MEM_COMMIT) return false;
    if (protection.Protect != PAGE_READWRITE &&
        (write || (protection.Protect != PAGE_READONLY && protection.Protect != PAGE_EXECUTE_READ))) return false;
    const GuestRegion pages{reinterpret_cast<uint64_t>(protection.BaseAddress), protection.RegionSize, 0, 0};
    return pages.contains(address, size);
}

void Invocation::break_guest(const CONTEXT &context) const noexcept
{
    const auto guest_stack = stack();
    const auto reason = context.X[0], payload = context.X[1];
    uint32_t result = 0;
    bool readable = accessible_pages(memory_.open(), payload, sizeof(result)) ||
                    accessible_pages(guest_stack, payload, sizeof(result));
    for (const auto *module : modules_)
        for (const auto &region : module->regions()) readable |= accessible_pages(region, payload, sizeof(result));
    if (context.X[2] >= sizeof(result) && readable)
        std::memcpy(&result, reinterpret_cast<const void *>(payload), sizeof(result));
    std::fprintf(stderr, "[RED] Horizon Break reason %#llx Result %#x\n", static_cast<unsigned long long>(reason), result);
    print_backtrace(context);
    std::fflush(stderr);
    if (!(reason & 0x80000000)) std::_Exit(42);
}

void Invocation::print_backtrace(const CONTEXT &context) const noexcept
{
    const auto guest_stack = stack();
    print_location("caller", context.Lr);
    auto frame = context.Fp;
    for (int i = 0; i < 12 && frame % 16 == 0; ++i) {
        std::array<uint64_t, 2> record;
        if (!accessible_pages(guest_stack, frame, sizeof(record))) break;
        std::memcpy(record.data(), reinterpret_cast<const void *>(frame), sizeof(record));
        print_location("<-", record[1]);
        if (record[0] <= frame) break;
        frame = record[0];
    }
    std::fputc('\n', stderr);
}

void Invocation::sample_thread(HANDLE thread, uint32_t guest_handle) const noexcept
{
    if (SuspendThread(thread) == DWORD(-1)) return;
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    const bool captured = GetThreadContext(thread, &context);
    std::array<uint64_t, 12> frames{};
    size_t count = 0;
    if (captured) {
        MEMORY_BASIC_INFORMATION stack_memory{};
        if (VirtualQuery(reinterpret_cast<const void *>(context.Sp), &stack_memory, sizeof(stack_memory))) {
            const GuestRegion region{reinterpret_cast<uint64_t>(stack_memory.BaseAddress),
                                     stack_memory.RegionSize, 0, 0};
            auto fp = context.Fp;
            while (count < frames.size() && fp % 16 == 0 && accessible_pages(region, fp, 16)) {
                uint64_t frame[2];
                std::memcpy(frame, reinterpret_cast<const void *>(fp), sizeof(frame));
                frames[count++] = frame[1];
                if (frame[0] <= fp) break;
                fp = frame[0];
            }
        }
    }
    ResumeThread(thread);
    if (!captured) return;
    std::fprintf(stderr, "[watch] Guest thread %#x ", guest_handle);
    print_location("PC", context.Pc);
    print_location("LR", context.Lr);
    for (size_t i = 0; i < count; ++i) print_location("<-", frames[i]);
    std::fputc('\n', stderr);
}

DWORD WINAPI Invocation::watch_main(void *argument) noexcept
{
    auto &self = *static_cast<Invocation *>(argument);
    while (WaitForSingleObject(self.watch_stop_, 2500) == WAIT_TIMEOUT) {
        self.sample_thread(self.main_native_, main_thread_handle);
        std::array<std::pair<uint32_t, HANDLE>, 96> samples{};
        {
            const std::unique_lock lock(self.svc_lock_, std::try_to_lock);
            if (lock) {
                for (size_t i = 0; i < self.workers_.size(); ++i) {
                    const auto &worker = self.workers_[i];
                    HANDLE duplicate = nullptr;
                    const auto process = GetCurrentProcess();
                    if (worker && worker->native && WaitForSingleObject(worker->finished, 0) == WAIT_TIMEOUT &&
                        DuplicateHandle(process, worker->native, process, &duplicate,
                                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0))
                        samples[i] = {worker->handle, duplicate};
                }
            }
        }
        for (const auto &[handle, thread] : samples) {
            if (!thread) continue;
            self.sample_thread(thread, handle);
            CloseHandle(thread);
        }
        std::fflush(stderr);
    }
    return 0;
}

uint64_t Invocation::query_memory(uint64_t destination, uint64_t address) const noexcept
{
    struct MemoryInfo {
        uint64_t base, size;
        uint32_t state, attribute, permission, ipc_count, device_count, padding;
    };
    static_assert(sizeof(MemoryInfo) == 40);
    bool writable = false;
    GuestRegion query{};
    uint64_t lower = 0;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    uint64_t upper = reinterpret_cast<uint64_t>(system.lpMaximumApplicationAddress) + 1;
    if (address >= upper) return result_invalid_address;
    const auto visit = [&](GuestRegion candidate) {
        if (!candidate.size) return;
        if (candidate.permission == 3 && destination && accessible_pages(candidate, destination, sizeof(MemoryInfo), true))
            writable = true;
        if (candidate.contains(address)) query = candidate;
        else if (address < candidate.address) upper = std::min(upper, candidate.address);
        else lower = std::max(lower, candidate.address + candidate.size);
    };
    for (const auto *module : modules_)
        for (const auto &region : module->regions()) visit(region);
    visit(stack());
    visit(memory_.open());
    visit(memory_.free());
    const auto alias = memory_.alias();
    if (alias.contains(address)) visit(memory_.alias_range_at(address));
    else visit(alias);
    if (accessible_pages(alias, destination, sizeof(MemoryInfo), true)) writable = true;
    visit(memory_.stack_region());
    for (const auto &region : shared_mappings_) visit(region);
    for (const auto &alias : stack_aliases_) visit(alias.view);
    if (destination && !writable) return result_invalid_address;
    uint32_t attribute = 0;
    if (!query.size) query = {lower, upper - lower, 0, 0};
    else if (!query.permission) {
        const auto end = std::min(upper, query.address + query.size);
        query.address = std::max(lower, query.address);
        query.size = end - query.address;
    } else if (query.state == 4 || query.state == 5) {
        MEMORY_BASIC_INFORMATION pages;
        if (!VirtualQuery(reinterpret_cast<const void *>(address), &pages, sizeof(pages))) return result_invalid_memory;
        const auto start = reinterpret_cast<uint64_t>(pages.BaseAddress);
        const auto end = std::min(query.address + query.size, start + pages.RegionSize);
        query.address = std::max(query.address, start);
        query.size = end - query.address;
        query.permission = pages.Protect == PAGE_READWRITE ? 3 : pages.Protect == PAGE_READONLY ? 1 : 0;
        for (const auto &alias : stack_aliases_) {
            if (GuestRegion{alias.source, alias.view.size, 0, 0}.contains(address)) {
                attribute = 1; // The source is borrowed by its stack alias.
                const auto end = std::min(query.address + query.size, alias.source + alias.view.size);
                query.address = std::max(query.address, alias.source);
                query.size = end - query.address;
                break;
            }
        }
        for (const auto &transfer : transfers_) {
            if (GuestRegion{transfer.address, transfer.size, 0, 0}.contains(address)) {
                attribute = 1;
                const auto end = std::min(query.address + query.size, transfer.address + transfer.size);
                query.address = std::max(query.address, transfer.address);
                query.size = end - query.address;
                break;
            }
        }
        const auto first = locked_pages_.cbegin() + page_index(query.address);
        const auto last = first + query.size / page_size;
        const auto current = locked_pages_.cbegin() + page_index(address);
        const bool locked = *current;
        const auto left = std::find(std::make_reverse_iterator(current), std::make_reverse_iterator(first), !locked).base();
        const auto right = std::find(current, last, !locked);
        query.address += (left - first) * page_size;
        query.size = (right - left) * page_size;
        if (locked) attribute = permission_locked;
    }
    if (!destination) return 0;
    const MemoryInfo info{query.address, query.size, query.state, attribute, query.permission, 0, 0, 0};
    std::memcpy(reinterpret_cast<void *>(destination), &info, sizeof(info));
    return 0;
}

uint64_t Invocation::set_memory_permission(uint64_t address, uint64_t size, uint64_t permission) noexcept
{
    if (address % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    DWORD protection;
    switch (permission) {
    case 0: protection = PAGE_NOACCESS; break;
    case 1: protection = PAGE_READONLY; break;
    case 3: protection = PAGE_READWRITE; break;
    default: return result_invalid_permission;
    }
    if (!mutable_memory(address, size)) return result_invalid_memory;
    const auto first = locked_pages_.cbegin() + page_index(address);
    const auto last = first + size / page_size;
    if (std::find(first, last, true) != last) return result_invalid_memory;
    DWORD previous;
    return memory_.protect(address, size, protection, previous) ? 0 : result_invalid_memory;
}

bool Invocation::mutable_memory(uint64_t address, uint64_t size) const noexcept
{
    if (borrowed_memory(address, size)) return false;
    if (memory_.open().contains(address, size)) return true;
    if (memory_.alias().contains(address, size)) return memory_.alias_committed_in(address, size) == size;
    for (const auto *module : modules_)
        for (const auto &region : module->regions())
            if (region.state == 4 && region.contains(address, size)) return true;
    return false;
}

bool Invocation::borrowed_memory(uint64_t address, uint64_t size) const noexcept
{
    const auto overlaps = [=](uint64_t start, uint64_t length) {
        if (!length || !size) return false;
        if (address < start) return start - address < size;
        return address - start < length;
    };
    return std::ranges::any_of(stack_aliases_, [&](const auto &alias) { return overlaps(alias.source, alias.view.size); }) ||
           std::ranges::any_of(transfers_, [&](const auto &item) { return overlaps(item.address, item.size); });
}

bool Invocation::guest_memory_access(uint64_t address, uint64_t size, bool write) const noexcept
{
    if (size && memory_.open().contains(address, size)) return memory_.heap_accessible(address, size, write);
    if (memory_.alias_accessible(address, size, write)) return true;
    if (accessible_pages(stack(), address, size, write)) return true;
    for (const auto *module : modules_)
        for (const auto &region : module->regions())
            if ((!write || region.permission == 3) && accessible_pages(region, address, size, write)) return true;
    for (const auto &alias : stack_aliases_)
        if (accessible_pages(alias.view, address, size, write)) return true;
    return false;
}

uint64_t Invocation::map_physical(uint64_t address, uint64_t size, bool commit) noexcept
{
    if (address % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    if (!memory_.alias().contains(address, size) || (!commit && borrowed_memory(address, size)))
        return result_invalid_memory;
    const auto used = module_bytes_ + memory_.committed_heap_size() + memory_.committed_alias_size();
    const auto pool = memory_.layout().app_pool;
    const auto result = memory_.map_physical(address, size, pool - std::min(used, pool), commit);
    if (!result && !commit) {
        const auto first = locked_pages_.begin() + page_index(address);
        std::fill_n(first, size / page_size, false);
    }
    if (trace_svc_)
        std::fprintf(stderr, "[horizon] %sPhysicalMemory %#llx+%#llx -> %#llx\n", commit ? "Map" : "Unmap",
                     static_cast<unsigned long long>(address), static_cast<unsigned long long>(size),
                     static_cast<unsigned long long>(result));
    return result;
}

uint64_t Invocation::map_stack(uint64_t destination, uint64_t source, uint64_t size) noexcept
{
    if ((destination | source) % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    if (!memory_.stack_region().contains(destination, size) || !mutable_memory(source, size)) return result_invalid_memory;
    const auto first = locked_pages_.cbegin() + page_index(source);
    const auto last = first + size / page_size;
    if (std::find(first, last, true) != last || !accessible_pages({source, size, 0, 0}, source, size, true))
        return result_invalid_memory;
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(reinterpret_cast<const void *>(destination), &info, sizeof(info)) || info.State != MEM_RESERVE ||
        !GuestRegion{reinterpret_cast<uint64_t>(info.BaseAddress), info.RegionSize, 0, 0}.contains(destination, size))
        return result_invalid_memory;
    auto slot = std::ranges::find_if(stack_aliases_, [](const auto &alias) { return !alias.view.size; });
    if (slot == stack_aliases_.end()) return result_out_of_memory;
    auto *mapped = VirtualAlloc(reinterpret_cast<void *>(destination), size, MEM_COMMIT, PAGE_READWRITE);
    if (!mapped) return result_out_of_memory;
    auto *original = reinterpret_cast<void *>(source);
    std::memcpy(mapped, original, size);
    DWORD previous;
    if (!memory_.protect(source, size, PAGE_NOACCESS, previous)) {
        VirtualFree(mapped, size, MEM_DECOMMIT);
        return result_invalid_memory;
    }
    *slot = {{destination, size, 0xb, 3}, source};
    return 0;
}

uint64_t Invocation::unmap_stack(uint64_t destination, uint64_t source, uint64_t size) noexcept
{
    if ((destination | source) % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    auto slot = std::ranges::find_if(stack_aliases_, [=](const auto &alias) {
        return alias.view.contains(destination, size) && source == alias.source + destination - alias.view.address;
    });
    if (slot == stack_aliases_.end()) return result_invalid_memory;
    const uint64_t before = destination - slot->view.address, after = slot->view.size - before - size;
    auto extra = stack_aliases_.end();
    if (before && after) {
        extra = std::ranges::find_if(stack_aliases_, [](const auto &alias) { return !alias.view.size; });
        if (extra == stack_aliases_.end()) return result_out_of_memory;
    }
    auto *original = reinterpret_cast<void *>(source);
    auto *mapped = reinterpret_cast<void *>(destination);
    DWORD previous;
    if (!memory_.protect(source, size, PAGE_READWRITE, previous)) return result_invalid_memory;
    std::memcpy(original, mapped, size);
    if (!VirtualFree(mapped, size, MEM_DECOMMIT)) {
        memory_.protect(source, size, previous, previous);
        return result_invalid_memory;
    }
    const StackAlias tail{{destination + size, after, 0xb, 3}, source + size};
    if (before) {
        slot->view.size = before;
        if (after) *extra = tail;
    } else *slot = after ? tail : StackAlias{};
    return 0;
}

uint64_t Invocation::wait_synchronization(uint64_t *r) noexcept
{
    constexpr uint64_t timed_out = 0xea01;
    constexpr uint64_t invalid_argument = 0x1c01;
    const auto count = static_cast<uint32_t>(r[2]);
    const auto timeout = std::bit_cast<int64_t>(r[3]);
    if (count > MAXIMUM_WAIT_OBJECTS) return invalid_argument;
    struct WaitHandles {
        std::array<HANDLE, MAXIMUM_WAIT_OBJECTS> native{};
        ~WaitHandles() { for (auto handle : native) if (handle) CloseHandle(handle); }
    } handles;
    std::unique_lock lock(svc_lock_);
    auto *cancellation_state = &main_cancellation_;
    if (current_guest_handle != main_thread_handle) {
        const auto thread = std::ranges::find_if(workers_, [](const auto &worker) {
            return worker && worker->handle == current_guest_handle;
        });
        if (thread == workers_.end()) return result_invalid_handle;
        cancellation_state = &(*thread)->cancellation;
    }
    auto &cancellation = *cancellation_state;
    if (std::exchange(cancellation.pending, false)) return result_cancelled;
    if (count) {
        const auto bytes = count * sizeof(uint32_t);
        bool readable = accessible_pages(memory_.open(), r[1], bytes) || accessible_pages(stack(), r[1], bytes);
        for (const auto *module : modules_)
            for (const auto &region : module->regions()) readable |= accessible_pages(region, r[1], bytes);
        if (!readable) return result_invalid_address;
        std::array<uint32_t, MAXIMUM_WAIT_OBJECTS> guest_handles{};
        std::memcpy(guest_handles.data(), reinterpret_cast<const void *>(r[1]), bytes);
        const auto process = GetCurrentProcess();
        for (uint32_t i = 0; i < count; ++i) {
            const auto handle = waitable_handle(guest_handles[i]);
            if (!handle || !DuplicateHandle(process, handle, process, &handles.native[i], SYNCHRONIZE, FALSE, 0))
                return result_invalid_handle;
        }
    }
    const uint64_t ms = timeout < 0 ? INFINITE : timeout / 1000000 + (timeout % 1000000 != 0);
    const auto duration = timeout < 0 ? INFINITE : static_cast<DWORD>(std::min<uint64_t>(ms, INFINITE - 1));
    const auto start = GetTickCount64();
    auto remaining = duration;
    for (;;) {
        cancellation.waiting = true;
        lock.unlock();
        // An empty wait set can only time out or be cancelled.
        const DWORD status = count ? WaitForMultipleObjectsEx(count, handles.native.data(), FALSE, remaining, TRUE)
                                   : SleepEx(remaining, TRUE);
        lock.lock();
        cancellation.waiting = false;
        if (std::exchange(cancellation.pending, false)) return result_cancelled;
        if (status == WAIT_IO_COMPLETION) {
            if (duration != INFINITE) {
                const auto elapsed = GetTickCount64() - start;
                remaining = elapsed >= duration ? 0 : static_cast<DWORD>(duration - elapsed);
            }
            continue;
        }
        if (!count || status == WAIT_TIMEOUT) return timed_out;
        if (status >= WAIT_OBJECT_0 + count) return result_invalid_handle;
        r[1] = status - WAIT_OBJECT_0;
        return 0;
    }
}

static void CALLBACK wake_cancelled_wait(ULONG_PTR) {}

uint64_t Invocation::cancel_synchronization(uint32_t handle) noexcept
{
    if (handle == current_thread_handle) handle = current_guest_handle;
    auto *worker = get_worker(handle);
    if (handle != main_thread_handle && !worker) return result_invalid_handle;
    auto &cancellation = worker ? worker->cancellation : main_cancellation_;
    const auto thread = worker ? worker->native : main_native_;
    // An APC wakes the alertable wait without consuming one of its 64 handle slots.
    if (cancellation.waiting && !cancellation.pending && !QueueUserAPC(wake_cancelled_wait, thread, 0))
        return result_invalid_handle;
    cancellation.pending = true;
    return 0;
}

uint64_t Invocation::set_memory_attribute(uint64_t address, uint64_t size, uint32_t mask, uint32_t value) noexcept
{
    if (address % page_size) return result_invalid_address;
    if (!size || size % page_size) return result_invalid_size;
    if (mask & ~permission_locked || value & ~mask) return result_invalid_permission;
    if (!mutable_memory(address, size)) return result_invalid_memory;
    if (mask) {
        const auto first = locked_pages_.begin() + page_index(address);
        std::fill(first, first + size / page_size, value != 0);
    }
    return 0;
}

GuestRegion Invocation::stack() const noexcept
{
    uint64_t base, size;
    current_guest_stack_info(&base, &size);
    return {base, size, 0xb, 3};
}

uint64_t Invocation::map_shared_memory(uint64_t handle, uint64_t address, uint64_t size, uint64_t permission) noexcept
{
    const auto expected_size = ipc_.shared_memory_size(static_cast<uint32_t>(handle));
    if (!expected_size) return result_invalid_handle;
    if (size != expected_size) return result_invalid_size;
    if (permission != 1) return result_invalid_permission;
    if (address % page_size || (!memory_.code_region().contains(address, size) &&
                                !memory_.stack_region().contains(address, size))) return result_invalid_address;
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(reinterpret_cast<const void *>(address), &info, sizeof(info)) || info.State != MEM_RESERVE ||
        !GuestRegion{reinterpret_cast<uint64_t>(info.BaseAddress), info.RegionSize, 0, 0}.contains(address, size))
        return result_invalid_memory;
    auto slot = std::ranges::find_if(shared_mappings_, [](const auto &region) { return !region.size; });
    if (slot == shared_mappings_.end()) return result_out_of_memory;
    auto *page = static_cast<std::byte *>(VirtualAlloc(reinterpret_cast<void *>(address), size, MEM_COMMIT, PAGE_READWRITE));
    if (!page) return result_out_of_memory;
    if (size == HidInput::shared_size) {
        // Guest allocations are in the same process. Keep the host's HID view
        // writable for input sampling and expose read-only access through Horizon.
        if (!ipc_.input().map(page)) {
            VirtualFree(page, size, MEM_DECOMMIT);
            return result_out_of_memory;
        }
    } else {
        clock_.write_time_page(page);
        DWORD previous;
        if (!VirtualProtect(page, size, PAGE_READONLY, &previous)) {
            VirtualFree(page, size, MEM_DECOMMIT);
            return result_invalid_permission;
        }
    }
    *slot = {address, size, 6, 1}; // SharedMemory, read-only.
    return 0;
}

uint64_t Invocation::unmap_shared_memory(uint64_t handle, uint64_t address, uint64_t size) noexcept
{
    if (!ipc_.shared_memory_size(static_cast<uint32_t>(handle))) return result_invalid_handle;
    auto slot = std::ranges::find_if(shared_mappings_, [=](const auto &region) { return region.size == size && region.address == address; });
    if (!size || slot == shared_mappings_.end()) return result_invalid_memory;
    if (size == HidInput::shared_size) ipc_.input().unmap(reinterpret_cast<const std::byte *>(address));
    if (!VirtualFree(reinterpret_cast<void *>(address), size, MEM_DECOMMIT)) return result_invalid_memory;
    *slot = {};
    return 0;
}

uint64_t Invocation::connect_port(uint64_t name, uint64_t &handle) noexcept
{
    constexpr char port[] = "sm:";
    bool readable = accessible_pages(memory_.open(), name, sizeof(port)) || accessible_pages(stack(), name, sizeof(port));
    for (const auto *module : modules_)
        for (const auto &region : module->regions()) readable |= accessible_pages(region, name, sizeof(port));
    if (!readable) return result_invalid_address;
    if (std::memcmp(reinterpret_cast<const void *>(name), port, sizeof(port)) != 0)
        return 0xea01;  // kernel ResultNotFound
    return ipc_.connect_sm(handle);
}

void Invocation::unsupported(uint32_t number) noexcept
{
    auto expected = no_unsupported_svc;
    if (unsupported_svc_.compare_exchange_strong(expected, number)) {
        const auto name = gate_module->name();
        std::fprintf(stderr, "[RED] Unimplemented Horizon gate %#x at %.*s+%#llx\n", number,
                     static_cast<int>(name.size()), name.data(), static_cast<unsigned long long>(gate_site));
        std::fflush(stderr);
    }
}

void Invocation::svc(uint32_t number, uint64_t *r, uint64_t caller) noexcept
{
    if (progress_yields_ && (number != 0x0b || r[0] != UINT64_MAX)) yield_history.reset();
    if (guest_timing.trace_work && guest_timing.work_start) {
        LARGE_INTEGER now, hz;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&hz);
        const auto &t = guest_timing;
        if (now.QuadPart - t.work_start >= hz.QuadPart / 500) {
            ULONG64 cycles = 0;
            QueryThreadCycleTime(GetCurrentThread(), &cycles);
            std::printf("[timing] Work gap thread %u start %lld end %lld Hz %lld cycles %lld svc %02x to %02x\n",
                        current_guest_handle, (long long)t.work_start, now.QuadPart, hz.QuadPart,
                        t.work_cycles && cycles >= t.work_cycles ? (long long)(cycles - t.work_cycles) : -1ll,
                        t.previous_svc, number);
        }
    }
    SvcTiming timing(number);
    const bool time_arbitration = guest_timing.presenting && timing.start.QuadPart &&
                                  (number == 0x1a || number == 0x34 || number == 0x35);
    std::unique_lock lock(svc_lock_, std::defer_lock);
    if (number != 0x0b && number != 0x18) lock.lock();
    if (guest_timing.wait_chain && timing.start.QuadPart) {
        if (lock.owns_lock()) QueryPerformanceCounter(&timing.entered);
        else timing.entered = timing.start;
    }
    switch (number) {
    case 0x01: { // SetHeapSize
        const auto old_size = memory_.committed_heap_size();
        if (r[1] < old_size && borrowed_memory(memory_.base() + r[1], old_size - r[1])) {
            r[0] = result_invalid_memory;
            break;
        }
        r[0] = memory_.resize(r[1]);
        if (!r[0]) {
            if (r[1] < old_size) {
                const auto first = locked_pages_.begin() + page_index(memory_.base());
                std::fill(first + r[1] / page_size, first + old_size / page_size, false);
            }
            r[1] = memory_.base();
        }
        break;
    }
    case 0x02: r[0] = set_memory_permission(r[0], r[1], r[2]); break;
    case 0x03: r[0] = set_memory_attribute(r[0], r[1], static_cast<uint32_t>(r[2]), static_cast<uint32_t>(r[3])); break;
    case 0x04: r[0] = map_stack(r[0], r[1], r[2]); break;
    case 0x05: r[0] = unmap_stack(r[0], r[1], r[2]); break;
    case 0x06: // QueryMemory
        r[0] = query_memory(r[0], r[2]);
        if (!r[0]) r[1] = 0;
        break;
    case 0x08: r[0] = create_thread(r); break;
    case 0x09: r[0] = start_thread(static_cast<uint32_t>(r[0])); break;
    case 0x0a: {
        if (current_guest_handle == main_thread_handle) std::_Exit(unsupported_svc_ == no_unsupported_svc ? 0 : 42);
        for (const auto &worker : workers_)
            if (worker && worker->handle == current_guest_handle) SetEvent(worker->finished);
        lock.unlock();
        ExitThread(0);
    }
    case 0x0b: { // SleepThread
        const auto duration = std::bit_cast<int64_t>(r[0]);
        LARGE_INTEGER start{}, end{};
        if (guest_timing.wait_chain) QueryPerformanceCounter(&start);
        bool hint = progress_yields_ && duration == -1 && yield_history.advancing(r);
        if (poll_yields_ && duration == -1 && !hint) {
            // Let the guest retry a short poll before a host handoff. Once the
            // budget expires every stalled iteration yields to the scheduler.
            static const auto limit = [] {
                LARGE_INTEGER hz;
                QueryPerformanceFrequency(&hz);
                return hz.QuadPart / 20000; // 50 microseconds
            }();
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            hint = yield_history.short_poll(now.QuadPart, limit);
        }
        if (hint)
            YieldProcessor();
        else if (!clock_.sleep(duration, short_sleeps_))
            unsupported(number);
        if (guest_timing.wait_chain) {
            QueryPerformanceCounter(&end);
            trace_wait_chain(duration > 0 ? "sleep" : hint ? "yield-hint" : "yield",
                             start.QuadPart, 0, end.QuadPart, 0, duration);
        }
        break;
    }
    case 0x0c: // GetThreadPriority
        r[0] = get_thread_info(static_cast<uint32_t>(r[1]), 0, r[1]);
        break;
    case 0x0d: r[0] = set_thread_priority(static_cast<uint32_t>(r[0]), static_cast<uint32_t>(r[1])); break;
    case 0x0e: // GetThreadCoreMask
        r[0] = get_thread_info(static_cast<uint32_t>(r[2]), 1, r[1]);
        if (!r[0]) get_thread_info(static_cast<uint32_t>(r[2]), 3, r[2]);
        break;
    case 0x0f: r[0] = set_thread_core_mask(static_cast<uint32_t>(r[0]), static_cast<int32_t>(r[1]), r[2]); break;
    case 0x10: { // GetCurrentProcessorNumber returns the modeled guest core.
        uint64_t core = 0;
        get_thread_info(current_thread_handle, 1, core);
        r[0] = core;
        break;
    }
    case 0x13: r[0] = map_shared_memory(r[0], r[1], r[2], r[3]); break;
    case 0x14: r[0] = unmap_shared_memory(r[0], r[1], r[2]); break;
    case 0x15: r[0] = create_transfer_memory(r); break;
    case 0x1e: // GetSystemTick returns the tick in x0.
        r[0] = clock_.ticks();
        break;
    case 0x16: r[0] = close_handle(static_cast<uint32_t>(r[0])); break;
    case 0x12: { // ClearEvent also succeeds if the event is already clear.
        const auto event = ipc_.wait_handle(static_cast<uint32_t>(r[0]));
        r[0] = !event ? result_invalid_handle : ResetEvent(event) ? 0 : result_invalid_memory;
        break;
    }
    case 0x17: {
        const auto event = ipc_.wait_handle(static_cast<uint32_t>(r[0]));
        r[0] = !event ? result_invalid_handle : WaitForSingleObject(event, 0) == WAIT_OBJECT_0 && ResetEvent(event) ? 0 : result_invalid_memory;
        break;
    }
    case 0x18: r[0] = wait_synchronization(r); break;
    case 0x19: r[0] = cancel_synchronization(static_cast<uint32_t>(r[0])); break;
    case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x34: case 0x35: {
        LARGE_INTEGER locked{}, validated{};
        if (time_arbitration) QueryPerformanceCounter(&locked);
        const auto address = number == 0x1a ? r[1] : r[0];
        const auto bytes = number == 0x34 && r[1] == 3 ? sizeof(uint64_t) : sizeof(uint32_t);
        const bool write = number == 0x34 ? r[1] == 1 : number != 0x35 || r[1] != 0;
        if (address % bytes || !guest_memory_access(address, bytes, write) ||
            (number == 0x1c && (r[1] % sizeof(uint32_t) || !guest_memory_access(r[1], sizeof(uint32_t))))) {
            r[0] = result_invalid_address;
            break;
        }
        uint64_t priority = main_thread_priority;
        get_thread_info(current_thread_handle, 0, priority);
        static const unsigned max_spin_us = [] {
            const char *value = std::getenv("DM_HORIZON_MUTEX_SPIN_US");
            if (!value || *value < '0' || *value > '9') return 0u;
            char *end;
            const auto requested = std::strtoul(value, &end, 10);
            if (*end || !requested) return 0u;
            for (const char *name : {"DM_HORIZON_WORKER_SPARE", "DM_HORIZON_MAIN_SPARE"}) {
                const char *spare = std::getenv(name);
                if (spare && std::string_view(spare) == "1") return 0u;
            }
            DWORD_PTR available, system;
            if (!GetProcessAffinityMask(GetCurrentProcess(), &available, &system) || std::popcount(available) < 3)
                return 0u;
            return static_cast<unsigned>(std::min(32ul, requested));
        }();
        unsigned spin_us = 0;
        if (number == 0x1a && max_spin_us) {
            uint64_t owner_mask = 0, waiter_mask = 0;
            get_thread_info(static_cast<uint32_t>(r[0]), 3, owner_mask);
            get_thread_info(current_thread_handle, 3, waiter_mask);
            if (owner_mask && waiter_mask && !(owner_mask & waiter_mask)) spin_us = max_spin_us;
        }
        if (time_arbitration) {
            QueryPerformanceCounter(&validated);
            auto &service = number == 0x1a ? guest_timing.mutex_service_lock : guest_timing.arb_service_lock;
            auto &validation = number == 0x1a ? guest_timing.mutex_validation : guest_timing.arb_validation;
            service += locked.QuadPart - timing.start.QuadPart;
            validation += validated.QuadPart - locked.QuadPart;
        }
        lock.unlock();
        const bool sample_wait = number == 0x34 && guest_timing.address_waits &&
            guest_timing.presenting && guest_timing.presentation % 16 == 0 && gate_module;
        const bool trace_wait = number == 0x34 && guest_timing.wait_chain;
        if (!sample_wait && !trace_wait) {
            bool spin_acquired = false;
            const Arbitration::SignalSite signal{current_guest_handle, static_cast<uint32_t>(priority), caller};
            r[0] = arbitration_.dispatch(number, r, static_cast<uint32_t>(priority), nullptr,
                                        number == 0x35 ? &signal : nullptr, spin_us, &spin_acquired);
            if (spin_us && guest_timing.presenting) {
                ++guest_timing.mutex_spins;
                guest_timing.mutex_spin_hits += spin_acquired;
            }
            break;
        }
        Arbitration::AddressWaitSample sample;
        if (sample_wait) {
            sample.capture_affinity = true;
            sample.prior_signaler = guest_timing.signal_handle.get();
            sample.prior_signal_thread = guest_timing.signal_thread;
        }
        const auto wait_mode = r[1];
        const auto wait_timeout = std::bit_cast<int64_t>(r[3]);
        r[0] = arbitration_.dispatch(number, r, static_cast<uint32_t>(priority), &sample);
        if (trace_wait && sample.queued.QuadPart)
            trace_wait_chain("address", sample.queued.QuadPart, sample.signalled.QuadPart, sample.returned.QuadPart,
                             sample.signal.thread);
        if (sample_wait && sample.queued.QuadPart) {
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            const auto since = [&](LARGE_INTEGER end, LARGE_INTEGER start) {
                return 1000.0 * (end.QuadPart - start.QuadPart) / frequency.QuadPart;
            };
            const auto name = gate_module->name();
            std::printf("[timing] Address wait after frame %llu thread %#x at %.*s+%#llx "
                        "mode %llu timeout %lld ns result %#llx: wait %.3f ms, wake to return %.3f ms, signal TID %lu\n",
                        static_cast<unsigned long long>(guest_timing.presentation), current_guest_handle,
                        static_cast<int>(name.size()), name.data(), static_cast<unsigned long long>(gate_site),
                        static_cast<unsigned long long>(wait_mode), static_cast<long long>(wait_timeout),
                        static_cast<unsigned long long>(r[0]), since(sample.returned, sample.queued),
                        sample.signalled.QuadPart ? since(sample.returned, sample.signalled) : 0.0,
                        static_cast<unsigned long>(sample.signal_thread));
            const auto location = [&](uint64_t address) {
                for (const auto *module : modules_)
                    if (const auto offset = module->code_offset(address))
                        return std::pair{module->name(), *offset};
                return std::pair{std::string_view{"unknown"}, int64_t{0}};
            };
            const auto [from, from_offset] = location(caller);
            const auto [to, to_offset] = location(sample.signal.caller);
            const bool measured = sample.producer_cycles_begin && sample.producer_cycles_end >= sample.producer_cycles_begin;
            const auto cycles = measured ? static_cast<long long>(sample.producer_cycles_end - sample.producer_cycles_begin) : -1ll;
            std::printf("[timing] Address producer after frame %llu: thread %#x priority %u, %lld CPU cycles, "
                        "host core %lu mask %#llx, wait caller %.*s+%#llx, signal caller %.*s+%#llx\n",
                        static_cast<unsigned long long>(guest_timing.presentation), sample.signal.thread,
                        sample.signal.priority, cycles, static_cast<unsigned long>(sample.signal_processor),
                        static_cast<unsigned long long>(sample.signal_affinity), static_cast<int>(from.size()), from.data(),
                        static_cast<unsigned long long>(from_offset), static_cast<int>(to.size()), to.data(),
                        static_cast<unsigned long long>(to_offset));
            if (sample.signal_thread && sample.signal_thread != guest_timing.signal_thread) {
                guest_timing.signal_thread = sample.signal_thread;
                guest_timing.signal_handle.reset(OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, sample.signal_thread));
            }
        }
        break;
    }
    case 0x1f: r[0] = connect_port(r[1], r[1]); break;
    case 0x21:
        r[0] = ipc_.send(static_cast<uint32_t>(r[0]), slots_.message(), {this,
            [](const void *invocation, uint64_t address, uint64_t size) noexcept {
                return static_cast<const Invocation *>(invocation)->guest_memory_access(address, size);
            },
            [](const void *invocation, uint64_t address, uint64_t size) noexcept {
                return static_cast<const Invocation *>(invocation)->guest_memory_access(address, size, false);
            }});
        break;
    case 0x25: // GetThreadId
        r[0] = get_thread_info(static_cast<uint32_t>(r[1]), 2, r[1]);
        break;
    case 0x29: // GetInfo
        switch (r[1]) {
        case 0: r[1] = 7; break; // Application core mask.
        case 1: r[1] = 0; break; // No additional real-time priority privileges.
        case 2: r[1] = memory_.alias().address; break;
        case 3: r[1] = memory_.alias().size; break;
        case 4: r[1] = memory_.base(); break;
        case 5: r[1] = memory_.capacity(); break;
        case 6: case 21: r[1] = memory_.layout().system_resource ? memory_.layout().app_pool :
                                std::min(memory_.capacity(), memory_.layout().app_pool); break;
        case 7: case 22: r[1] = module_bytes_ + memory_.committed_heap_size() + memory_.committed_alias_size(); break;
        case 8: r[1] = 0; break; // Horizon debugger attachment.
        case 11: { // RandomEntropy
            uint64_t entropy;
            if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&entropy), sizeof(entropy),
                                BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
                unsupported(number);
                r[0] = result_not_implemented;
                return;
            }
            r[1] = entropy;
            break;
        }
        case 12: r[1] = memory_.full().address; break;
        case 13: r[1] = memory_.full().size; break;
        case 14: r[1] = memory_.stack_region().address; break;
        case 15: r[1] = memory_.stack_region().size; break;
        case 16: r[1] = memory_.layout().system_resource; break;
        case 17: r[1] = 0; break; // The host has no kernel-managed system-resource pages.
        case 18: r[1] = memory_.layout().program_id; break;
        case 20: r[1] = reinterpret_cast<uint64_t>(exception_context_.data()); break; // UserExceptionContextAddress
        case 23: r[1] = 1; break; // Application process.
        case 28: // AliasRegionExtraSize. The reservation has no extra alias range.
        case 29: case 30: case 31: case 32: // Remote GPU region and usage.
            r[1] = 0;
            break;
        case 33: r[1] = page_size; break;
        default:
            if (unsupported_svc_ == no_unsupported_svc) std::fprintf(stderr, "[RED] Unimplemented Horizon GetInfo type %llu (handle %#llx, subtype %llu)\n",
                                       static_cast<unsigned long long>(r[1]), static_cast<unsigned long long>(r[2]),
                                       static_cast<unsigned long long>(r[3]));
            unsupported(number);
            r[0] = result_not_implemented;
            return;
        }
        r[0] = 0;
        break;
    case 0x2c: case 0x2d: r[0] = map_physical(r[0], r[1], number == 0x2c); break;
    default:
        if (unsupported_svc_ == no_unsupported_svc) std::fprintf(stderr, "[RED] Horizon SVC arguments x0 %#llx x1 %#llx x2 %#llx x3 %#llx\n",
                                   static_cast<unsigned long long>(r[0]), static_cast<unsigned long long>(r[1]),
                                   static_cast<unsigned long long>(r[2]), static_cast<unsigned long long>(r[3]));
        unsupported(number);
        r[0] = result_not_implemented;
        break;
    }
}

} // namespace

void test_windows_alias_access()
{
    AddressSpace memory(heap_step, MemoryLayout(false));
    const auto base = memory.alias().address;
    const auto check = [&](uint64_t address, uint64_t size) {
        for (bool write : {false, true})
            if (memory.alias_accessible(address, size, write) != accessible_pages(memory.alias(), address, size, write))
                throw std::runtime_error("Alias access differs from Windows page protection");
    };
    const auto middle = base + page_size;
    const auto verify = [&] {
        for (unsigned i = 0; i < 4; ++i) {
            check(base + i * page_size, page_size);
            check(base + (i + 1) * page_size - 1, 2);
        }
        check(base, 3 * page_size);
        check(base - 1, 2);
        check(base + memory.alias().size, 1);
    };
    verify();
    if (memory.map_physical(base, 3 * page_size, 2 * page_size, true) != result_limit_reached)
        throw std::runtime_error("Alias page limit was not enforced");
    verify();
    if (memory.map_physical(base, 3 * page_size, 3 * page_size, true))
        throw std::runtime_error("Cannot commit alias test pages");
    verify();
    for (DWORD permission : {PAGE_READONLY, PAGE_NOACCESS, PAGE_READWRITE, PAGE_READONLY}) {
        DWORD previous;
        if (!memory.protect(middle, page_size, permission, previous))
            throw std::runtime_error("Cannot change alias page protection");
        verify();
    }
    if (memory.map_physical(base, 3 * page_size, 0, true))
        throw std::runtime_error("Cannot recommit alias test pages");
    verify();
    if (memory.map_physical(middle, page_size, 0, false))
        throw std::runtime_error("Cannot decommit middle alias page");
    verify();
    if (memory.map_physical(base, 3 * page_size, page_size, true) ||
        memory.committed_alias_size() != 3 * page_size)
        throw std::runtime_error("Incorrect overlapping alias commit accounting");
    verify();
    std::puts("Windows alias access agrees with live page permissions");
}

static uint64_t invoke_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity,
                           uint64_t tick_hz, bool game)
{
    if (prefixes.empty()) throw std::invalid_argument("A Windows NSO entry module is required");
    ThreadSlots slots;
    AddressSpace memory(heap_capacity, MemoryLayout(game));
    auto available_code = memory.code();
    std::vector<std::unique_ptr<NsoModule>> storage;
    std::vector<NsoModule *> modules;
    for (const auto &prefix : prefixes) {
        auto module = std::make_unique<NsoModule>(prefix, slots.offset(), available_code);
        available_code = available_code.subspan(module->allocation_size());
        modules.push_back(module.get());
        storage.push_back(std::move(module));
    }
    // The command line lists modules from importer to provider. Check the
    // declared dependencies before any initializer can run.
    for (size_t i = 0; i < modules.size(); ++i) {
        for (auto name : modules[i]->dependencies()) {
            const auto providers = std::ranges::count_if(modules, [name](auto *module) { return module->has_name(name); });
            if (providers != 1)
                throw std::runtime_error("Missing or ambiguous Windows NSO dependency: " + std::string(name));
            if (std::ranges::none_of(std::span(modules).subspan(i + 1), [name](auto *module) { return module->has_name(name); }))
                throw std::runtime_error("List each NSO dependency after its importers: " + std::string(name));
        }
    }
    std::vector<HostImport> host_imports;
    if (game) {
        const auto graphics = windows_graphics_imports();
        host_imports.assign(graphics.begin(), graphics.end());
        host_imports.push_back({"_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE",
                                reinterpret_cast<uint64_t>(standard_user_time)});
        host_imports.push_back({"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeE",
                                reinterpret_cast<uint64_t>(local_calendar)});
        host_imports.push_back({"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_",
                                reinterpret_cast<uint64_t>(standard_snapshot)});
        host_imports.push_back({"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_",
                                reinterpret_cast<uint64_t>(snapshot_span)});
        host_imports.push_back({"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_",
                                reinterpret_cast<uint64_t>(snapshot_user_change)});
        const auto accounts = windows_account_imports();
        host_imports.insert(host_imports.end(), accounts.begin(), accounts.end());
        const auto settings = windows_settings_imports();
        host_imports.insert(host_imports.end(), settings.begin(), settings.end());
        host_imports.push_back({"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi",
                                reinterpret_cast<uint64_t>(pop_pushed_open_users)});
        const auto audio = windows_audio_imports();
        size_t movie_count = 0;
        const auto *movies = windows_movie_imports(&movie_count);
        for (const auto &movie : std::span(movies, movie_count)) {
            host_imports.push_back({movie.name, movie.address});
        }
        host_imports.insert(host_imports.end(), audio.begin(), audio.end());
        const auto audio_out = windows_audio_out_imports();
        host_imports.insert(host_imports.end(), audio_out.begin(), audio_out.end());
        const auto hid_trace = windows_hid_trace_imports();
        host_imports.insert(host_imports.end(), hid_trace.begin(), hid_trace.end());
        host_imports.push_back({"_ZN2nn2os14FlushDataCacheEPKvm",
                                reinterpret_cast<uint64_t>(flush_guest_data_cache)});
        host_imports.push_back({"_ZN2nn2os19GetCurrentStackInfoEPmS1_",
                                reinterpret_cast<uint64_t>(current_guest_stack_info)});
        // Keep play reporting local, as the other hosts do in hle_offline.c.
        host_imports.push_back({"_ZN2nn5prepo10PlayReport4SaveEv",
                                reinterpret_cast<uint64_t>(finish_offline_play_report)});
        host_imports.push_back({"_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE",
                                reinterpret_cast<uint64_t>(finish_offline_user_play_report)});
        host_imports.push_back({"_ZN2nn5prepo28RequestImmediateTransmissionEv",
                                reinterpret_cast<uint64_t>(finish_offline_play_report_transmission)});
        // The Windows guest runs offline. Initialization establishes no system
        // networking session and availability queries report disconnection.
        host_imports.push_back({"_ZN2nn7friends10InitializeEv", reinterpret_cast<uint64_t>(initialize_offline_friends)});
        host_imports.push_back({"_ZN2nn7friends27CheckFriendListAvailabilityEPbRKNS_7account3UidE",
                                reinterpret_cast<uint64_t>(offline_friend_list_available)});
        host_imports.push_back({"_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb",
                                reinterpret_cast<uint64_t>(offline_play_history_key)});
        host_imports.push_back({"_ZN2nn4nifm10InitializeEv", reinterpret_cast<uint64_t>(initialize_offline_network)});
        host_imports.push_back({"_ZN2nn4nifm18IsNetworkAvailableEv", reinterpret_cast<uint64_t>(offline_network_available)});
        host_imports.push_back({"_ZN2nn6socket10InitializeEPvmmi", reinterpret_cast<uint64_t>(initialize_offline_sockets)});
        host_imports.push_back({"nnsslInitialize", reinterpret_cast<uint64_t>(initialize_offline_network)});
        host_imports.push_back({"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE",
                                reinterpret_cast<uint64_t>(offline_pseudo_device_id)});
        host_imports.push_back({"_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi",
                                reinterpret_cast<uint64_t>(windows_apm_set_configuration)});
        host_imports.push_back({"_ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE",
                                reinterpret_cast<uint64_t>(windows_apm_get_configuration)});
        host_imports.push_back({"_ZN2nn2oe24GetExpectedVolumeBalanceEPfS1_",
                                reinterpret_cast<uint64_t>(get_applet_volume_balance)});
        host_imports.push_back({"_ZN2nn2oe24SetExpectedVolumeBalanceEff",
                                reinterpret_cast<uint64_t>(set_applet_volume_balance)});
        host_imports.push_back({"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",
                                reinterpret_cast<uint64_t>(Invocation::guest_get_shared_fonts)});
        host_imports.push_back({"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",
                                reinterpret_cast<uint64_t>(Invocation::guest_font_load_state)});
        host_imports.push_back({"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",
                                reinterpret_cast<uint64_t>(Invocation::guest_font_address)});
        host_imports.push_back({"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",
                                reinterpret_cast<uint64_t>(Invocation::guest_font_size)});
        host_imports.push_back({decode_font_symbol, reinterpret_cast<uint64_t>(Invocation::guest_decode_font)});
        host_imports.push_back({"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE",
                                reinterpret_cast<uint64_t>(Invocation::guest_get_display_vsync_event)});
        if (windows_prepare_amiibo()) {
            size_t count = 0;
            const auto *amiibo = windows_amiibo_imports(&count);
            for (const auto &entry : std::span(amiibo, count))
                host_imports.push_back({entry.name, entry.address});
        } else {
            host_imports.push_back({"_ZN2nn3nfp10InitializeEv", reinterpret_cast<uint64_t>(initialize_nfp)});
            host_imports.push_back({"_ZN2nn3nfp8FinalizeEv", reinterpret_cast<uint64_t>(finalize_nfp)});
            host_imports.push_back({"_ZN2nn3nfp8GetStateEv", reinterpret_cast<uint64_t>(nfp_state)});
            host_imports.push_back({"_ZN2nn3nfp29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE",
                                    reinterpret_cast<uint64_t>(Invocation::guest_nfp_availability_event)});
            host_imports.push_back({"_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii", reinterpret_cast<uint64_t>(list_nfp_devices)});
            host_imports.push_back({"_ZN2nn3nfc10InitializeEv", reinterpret_cast<uint64_t>(initialize_nfc)});
            host_imports.push_back({"_ZN2nn3nfc8FinalizeEv", reinterpret_cast<uint64_t>(finalize_nfc)});
            host_imports.push_back({"_ZN2nn3nfc8GetStateEv", reinterpret_cast<uint64_t>(nfc_state)});
            host_imports.push_back({"_ZN2nn3nfc12IsNfcEnabledEv", reinterpret_cast<uint64_t>(nfc_enabled)});
        }
        host_imports.push_back({"_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20ControllerSupportArgE",
                                reinterpret_cast<uint64_t>(Invocation::guest_controller_support)});
    }
    for (auto *module : modules) module->link(modules, host_imports);
    if (game) windows_prewarm_graphics();
    Invocation invocation(modules, slots, memory, tick_hz);
    return invocation.run(game);
}

uint64_t run_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz)
{
    return invoke_nso(prefixes, heap_capacity, tick_hz, false);
}

void boot_nso_game(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz)
{
    const auto stack = environment_number("DM_HORIZON_MAIN_STACK", default_thread_stack);
    if (stack < page_size || stack % page_size)
        throw std::invalid_argument("Invalid Windows Horizon main thread stack size");
    struct Boot {
        std::span<const std::filesystem::path> prefixes;
        uint64_t heap, ticks;
        std::exception_ptr exception{};
    } boot{prefixes, heap_capacity, tick_hz};
    // Horizon commits the guest's initial stack. A single AArch64 SUB can
    // move SP past Windows' guard page before the guest touches the frame.
    const auto entry = [](void *argument) -> DWORD {
        auto &state = *static_cast<Boot *>(argument);
        try {
            static_cast<void>(invoke_nso(state.prefixes, state.heap, state.ticks, true));
        } catch (...) {
            state.exception = std::current_exception();
        }
        return 0;
    };
    const auto thread = CreateThread(nullptr, stack, entry, &boot, 0, nullptr);
    if (!thread) fail("Start Windows Horizon main thread");
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    if (boot.exception) std::rethrow_exception(boot.exception);
}

bool windows_guest_readable(uint64_t address, uint64_t size) noexcept
{
    return active && active->accessible(address, size, false);
}

bool windows_linear_unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept
{
    if (active) return active->linear_unchanged(address, size, ticket);
    ticket = 0;
    return false;
}

unsigned windows_guest_present_interval(unsigned requested) noexcept
{
    return active ? active->present_interval(requested) : requested;
}

void windows_guest_graphics_wait(int64_t start, int64_t grant, int64_t end, const char *owner, const char *caller) noexcept
{
    if (!guest_timing.trace_work) return;
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    if (end - start >= hz.QuadPart / 1000)
        std::printf("[timing] Graphics wait thread %u start %lld end %lld Hz %lld grant %lld owner %s caller %s\n",
                    current_guest_handle, (long long)start, (long long)end, hz.QuadPart,
                    (long long)grant, owner, caller);
}

void windows_guest_frame_timing() noexcept
{
    if (active) active->record_presented_frame();
    if (!guest_timing.enabled) return;
    guest_timing.presenting = true;
    ++guest_timing.presentation;
    if (guest_timing.hitches) {
        LARGE_INTEGER now, frequency;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        auto &t = guest_timing;
        const double ms = 1000.0 / frequency.QuadPart;
        const double interval = (now.QuadPart - t.last_present) * ms;
        int64_t other = 0;
        for (size_t i = 0; i < t.time.size(); ++i)
            if (i != 0x34) other += t.time[i];
        if (t.last_present && interval >= 23.0)
            std::printf("[timing] Guest frame %llu interval %.2f ms, address wait %.2f ms, other SVC %.2f ms, %.2f M cycles\n",
                        static_cast<unsigned long long>(t.presentation), interval,
                        (t.time[0x34] - t.last_wait) * ms, (other - t.last_other) * ms,
                        t.last_cycles && cycles >= t.last_cycles ? (cycles - t.last_cycles) / 1e6 : 0.0);
        t.last_present = now.QuadPart;
        t.last_cycles = cycles;
        t.last_wait = t.time[0x34];
        t.last_other = other;
    }
    if (++guest_timing.frames < 120) return;
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    FILETIME creation, exit, kernel, user;
    if (GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) {
        const auto ticks = [](FILETIME time) { return uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime; };
        const auto cpu = ticks(kernel) + ticks(user);
        if (guest_timing.cpu) std::printf("[timing] Presenting guest thread %#x CPU %.2f ms/frame, SVC wall time per frame:",
                                       current_guest_handle, (cpu - guest_timing.cpu) / 1200000.0);
        else std::printf("[timing] First interval for presenting guest thread %#x, SVC wall time per frame:",
                         current_guest_handle);
        guest_timing.cpu = cpu;
        for (size_t i = 0; i < guest_timing.calls.size(); ++i)
            if (guest_timing.calls[i] && guest_timing.time[i] * 10000 > frequency.QuadPart)
                std::printf(" %zx=%.2fms/%.1f", i, guest_timing.time[i] * (1000.0 / frequency.QuadPart / 120),
                            guest_timing.calls[i] / 120.0);
        if (guest_timing.calls[0x34] || guest_timing.calls[0x35]) {
            const double to_ms = 1000.0 / frequency.QuadPart / 120;
            std::printf(" | Address arbitration service lock %.2f ms, validation %.2f ms",
                        guest_timing.arb_service_lock * to_ms, guest_timing.arb_validation * to_ms);
        }
        if (guest_timing.calls[0x1a]) {
            const double to_ms = 1000.0 / frequency.QuadPart / 120;
            std::printf(" | Mutex arbitration service lock %.2f ms, validation %.2f ms",
                        guest_timing.mutex_service_lock * to_ms, guest_timing.mutex_validation * to_ms);
        }
        std::printf(" | %.1f counter gates/frame", guest_timing.counter_gates / 120.0);
        if (guest_timing.mutex_spins)
            std::printf(" | %u/%u eligible mutex acquisitions completed during short spin",
                        guest_timing.mutex_spin_hits, guest_timing.mutex_spins);
        std::puts("");
        std::fflush(stdout);
    }
    guest_timing.frames = 0;
    guest_timing.counter_gates = 0;
    guest_timing.mutex_spins = guest_timing.mutex_spin_hits = 0;
    guest_timing.calls.fill(0);
    guest_timing.time.fill(0);
    guest_timing.last_wait = guest_timing.last_other = 0;
    guest_timing.arb_service_lock = guest_timing.arb_validation = 0;
    guest_timing.mutex_service_lock = guest_timing.mutex_validation = 0;
}

bool windows_guest_writable(uint64_t address, uint64_t size) noexcept
{
    return active && active->accessible(address, size, true);
}

bool windows_attach_readable_event(void *event, void *native, int clear_mode) noexcept
{
    return active && Invocation::attach_readable_event(event, native, clear_mode);
}

extern "C" uint32_t hle_hid_connected_npad()
{
    return active ? active->primary_npad_id() : 0x20;
}

void windows_guest_location(const char *label, uint64_t address) noexcept
{
    if (active) {
        active->location(label, address);
        std::fputc('\n', stderr);
    }
}

uint64_t windows_guest_symbol(std::string_view name) noexcept
{
    return active ? active->symbol(name) : 0;
}

uint64_t windows_guest_data_symbol(std::string_view name) noexcept
{
    return active ? active->data_symbol(name) : 0;
}
