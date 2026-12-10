#include "horizon.h"
#include "graphics_bridge.h"
#include "guest_audio.h"
#include "hid_input.h"
#include "hipc.h"
#include "nso_module.h"
#include "nintendo_ext_font.h"

#include <windows.h>
#include <bcrypt.h>
#include <winternl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace {

constexpr uint64_t page_size = 0x1000;
constexpr uint64_t heap_step = 0x200000;
constexpr uint64_t code_region_size = 0x10000000;
constexpr uint64_t alias_size = 0x10000000;
constexpr uint64_t stack_region_size = 0x10000000;
constexpr uint64_t default_app_pool = 0xcd500000;
constexpr uint64_t result_out_of_memory = 0xD001;
constexpr uint64_t result_invalid_size = 0xCA01;
constexpr uint64_t result_invalid_address = 0xCC01;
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
constexpr uint64_t result_invalid_state = 0xfa01;

class Arbitration {
public:
    uint64_t dispatch(uint32_t number, const uint64_t *r, uint32_t priority) noexcept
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
                return wait({Kind::mutex, r[1], 0, static_cast<uint32_t>(r[2]), priority}, -1);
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
            return wait({Kind::address, r[0], 0, 0, priority}, timeout);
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
                        if (!node->signalled && node->kind == Kind::address && node->address == r[0]) ++waiting;
                    if (waiting) replacement = count <= 0 ? expected - 2 : waiting <= count ? expected - 1 : expected;
                }
                if (!word(r[0]).compare_exchange_strong(expected, replacement)) return result_invalid_state;
            }
            for (int32_t i = 0; count <= 0 || i < count; ++i) {
                auto *node = pick(Kind::address, r[0]);
                if (!node) break;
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
    };
    static constexpr uint32_t waiters_bit = 0x40000000;
    SRWLOCK lock_ = SRWLOCK_INIT;
    Waiter *waiters_ = nullptr;
    uint64_t next_order_ = 0;

    static std::atomic_ref<uint32_t> word(uint64_t address) noexcept
    {
        return std::atomic_ref(*reinterpret_cast<uint32_t *>(address));
    }

    Waiter *pick(Kind kind, uint64_t address, const Waiter *skip = nullptr) const noexcept
    {
        Waiter *best = nullptr;
        for (auto *node = waiters_; node; node = node->next) {
            if (node == skip || node->signalled || node->kind != kind ||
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
        node.signalled = true;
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

    uint64_t wait(Waiter node, int64_t ns) noexcept
    {
        if (!ns) return result_timed_out;
        node.order = next_order_++;
        node.next = waiters_;
        waiters_ = &node;
        const uint64_t start = GetTickCount64();
        const uint64_t duration = ns < 0 ? 0 : ns / 1000000 + (ns % 1000000 != 0);
        while (!node.signalled) {
            const auto elapsed = GetTickCount64() - start;
            if (ns >= 0 && elapsed >= duration) break;
            const auto ms = ns < 0 ? INFINITE : static_cast<DWORD>(std::min<uint64_t>(duration - elapsed, INFINITE - 1));
            if (!SleepConditionVariableSRW(&node.ready, &lock_, ms, 0) && GetLastError() != ERROR_TIMEOUT)
                break;
        }
        auto **link = &waiters_;
        while (*link != &node) link = &(*link)->next;
        *link = node.next;
        return node.signalled ? 0 : result_timed_out;
    }
};

bool is_main_thread(uint64_t handle) noexcept
{
    const auto value = static_cast<uint32_t>(handle);
    return value == main_thread_handle || value == current_thread_handle;
}

void flush_guest_data_cache(const void *, size_t size) noexcept
{
    // Guest RAM is coherent Windows memory. Devices see it through the host
    // APIs, which own cache maintenance for their mapped or uploaded buffers.
    if (size) std::atomic_thread_fence(std::memory_order_seq_cst);
}

uint32_t finish_offline_play_report(void *) noexcept { return 0; }
uint32_t finish_offline_user_play_report(void *, const void *) noexcept { return 0; }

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
    explicit AddressSpace(uint64_t capacity) : capacity_(capacity)
    {
        if (!capacity || capacity % heap_step || capacity >= (uint64_t{1} << 39))
            throw std::invalid_argument("Windows Horizon heap capacity must be a multiple of 2 MiB");
        reserve_ = static_cast<std::byte *>(VirtualAlloc(nullptr, code_region_size + alias_size + stack_region_size + capacity,
                                                         MEM_RESERVE, PAGE_NOACCESS));
        if (!reserve_) fail("Reserve Windows Horizon memory regions");
        base_ = reserve_ + code_region_size + alias_size + stack_region_size;
    }
    ~AddressSpace() { VirtualFree(reserve_, 0, MEM_RELEASE); }

    uint64_t base() const noexcept { return reinterpret_cast<uint64_t>(base_); }
    uint64_t capacity() const noexcept { return capacity_; }
    uint64_t committed_heap_size() const noexcept { return size_; }
    GuestRegion open() const noexcept { return {base(), size_, 5, 3}; }
    GuestRegion free() const noexcept { return {base() + size_, capacity_ - size_, 0, 0}; }
    GuestRegion full() const noexcept { return {reinterpret_cast<uint64_t>(reserve_), code_region_size + alias_size + stack_region_size + capacity_, 0, 0}; }
    std::span<std::byte> code() const noexcept { return {reserve_, code_region_size}; }
    GuestRegion code_region() const noexcept { return {full().address, code_region_size, 0, 0}; }
    GuestRegion alias() const noexcept { return {full().address + code_region_size, alias_size, 0, 0}; }
    GuestRegion stack_region() const noexcept { return {alias().address + alias_size, stack_region_size, 0, 0}; }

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
        heap_protection_.resize(size / page_size, PAGE_READWRITE);
        size_ = size;
        return 0;
    }

private:
    std::byte *reserve_, *base_;
    uint64_t capacity_, size_ = 0;
    // The host owns heap commits and permissions. Under the SVC lock, check
    // the touched pages without VirtualQuery scanning the rest of the heap.
    std::vector<uint8_t> heap_protection_;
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

    bool sleep(int64_t ns) const noexcept
    {
        if (ns <= 0) {
            SwitchToThread();
            return true;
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
    static unsigned guest_get_shared_fonts(int *count, SharedFontData *out, int capacity, uint64_t language) noexcept;
    bool accessible(uint64_t address, uint64_t size, bool write) noexcept
    {
        const std::lock_guard lock(svc_lock_);
        return guest_memory_access(address, size, write);
    }
    void location(const char *label, uint64_t address) const noexcept { print_location(label, address); }
    uint64_t symbol(std::string_view name) const noexcept;

private:
    struct Worker {
        Invocation *invocation = nullptr;
        uint64_t entry = 0, argument = 0;
        uint32_t handle = 0, id = 0, priority = 0, core = 0;
        uint64_t core_mask = 1;
        bool open = true;
        HANDLE native = nullptr, finished = nullptr;
        ThreadSlots::State slots;
        ~Worker() { if (native) CloseHandle(native); if (finished) CloseHandle(finished); }
    };
    static DWORD WINAPI worker_main(void *argument) noexcept;
    uint64_t create_thread(uint64_t *registers) noexcept;
    uint64_t start_thread(uint32_t handle) noexcept;
    Worker *get_worker(uint32_t handle) const noexcept;
    HANDLE waitable_handle(uint32_t handle) noexcept;
    uint64_t close_handle(uint32_t handle) noexcept;
    uint64_t create_transfer_memory(uint64_t *registers) noexcept;
    uint64_t get_thread_info(uint32_t handle, uint32_t which, uint64_t &value) const noexcept;
    uint64_t set_thread_core_mask(uint32_t handle, int32_t core, uint64_t mask) noexcept;
    void apply_core_mask(HANDLE thread, uint64_t mask) const noexcept;
    void svc(uint32_t number, uint64_t *regs) noexcept;
    void break_guest(const CONTEXT &context) const noexcept;
    uint64_t query_memory(uint64_t destination, uint64_t address) const noexcept;
    uint64_t set_memory_permission(uint64_t address, uint64_t size, uint64_t permission) noexcept;
    uint64_t set_memory_attribute(uint64_t address, uint64_t size, uint32_t mask, uint32_t value) noexcept;
    bool mutable_memory(uint64_t address, uint64_t size) const noexcept;
    bool borrowed_memory(uint64_t address, uint64_t size) const noexcept;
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
    uint64_t main_core_mask_ = 1;
    HANDLE watch_stop_ = nullptr, watch_thread_ = nullptr, main_native_ = nullptr;
    alignas(page_size) std::array<std::byte, page_size> exception_context_{};
    const bool trace_svc_ = GetEnvironmentVariableW(L"DM_SVC", nullptr, 0) != 0;
    static constexpr uint32_t no_unsupported_svc = UINT32_MAX;
    std::atomic<uint32_t> unsupported_svc_{no_unsupported_svc};
};

thread_local Invocation *active;
thread_local uint32_t current_guest_handle = main_thread_handle;
struct GuestTiming {
    bool enabled = GetEnvironmentVariableW(L"DM_HORIZON_TIMING", nullptr, 0) != 0;
    unsigned frames = 0;
    uint64_t cpu = 0;
    std::array<uint32_t, 64> calls{};
    std::array<int64_t, 64> time{};
    int64_t arb_service_lock = 0, arb_validation = 0;
};
thread_local GuestTiming guest_timing;

struct SvcTiming {
    LARGE_INTEGER start{};
    uint32_t number;
    explicit SvcTiming(uint32_t svc) : number(svc)
    {
        if (guest_timing.enabled && current_guest_handle == main_thread_handle &&
            number < guest_timing.calls.size()) QueryPerformanceCounter(&start);
    }
    ~SvcTiming()
    {
        if (!start.QuadPart) return;
        LARGE_INTEGER end;
        QueryPerformanceCounter(&end);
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
    if (game && GetEnvironmentVariableW(L"DM_HORIZON_WATCH", nullptr, 0)) {
        const auto process = GetCurrentProcess();
        watch_stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!watch_stop_ ||
            !DuplicateHandle(process, GetCurrentThread(), process, &main_native_,
                             THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0))
            fail("Initialize Windows guest watchdog");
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
        host.apply_core_mask(GetCurrentThread(), worker->core_mask);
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
    worker->native = CreateThread(nullptr, 0, worker_main, worker, 0, nullptr);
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
    value = which == 0 ? main_thread_priority : which == 1 ? main_core_ : which == 2 ? main_thread_id : main_core_mask_;
    return 0;
}

void Invocation::apply_core_mask(HANDLE thread, uint64_t mask) const noexcept
{
    DWORD_PTR available, system;
    if (!thread || !GetProcessAffinityMask(GetCurrentProcess(), &available, &system)) return;
    static const auto classes = [] {
        std::array<uint8_t, sizeof(DWORD_PTR) * 8> result{};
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
                result[entry.CpuSet.LogicalProcessorIndex] = entry.CpuSet.EfficiencyClass;
            offset += entry.Size;
        }
        return result;
    }();
    DWORD_PTR selected = 0;
    for (unsigned core = 0; core < 3 && available; ++core) {
        // Keep Horizon's virtual mask while mapping its cores onto the fastest
        // allowed host CPUs. Windows numbering can put efficiency cores first.
        unsigned host_core = std::countr_zero(available);
        for (DWORD_PTR remaining = available & (available - 1); remaining; remaining &= remaining - 1) {
            const unsigned id = std::countr_zero(remaining);
            if (classes[id] > classes[host_core]) host_core = id;
        }
        if (mask & (uint64_t{1} << core)) selected |= DWORD_PTR{1} << host_core;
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
    if (worker) apply_core_mask(worker->native, mask);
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
            svc(gate->argument, context.X);
            if (trace_svc_)
                std::fprintf(stderr, " -> x0 %#llx x1 %#llx\n", static_cast<unsigned long long>(context.X[0]),
                             static_cast<unsigned long long>(context.X[1]));
        }
        break;
    case GateKind::counter:
        if (gate->argument == 18) slots_.set_x18(clock_.ticks());
        else if (gate->argument < 31) context.X[gate->argument] = clock_.ticks();
        break;
    case GateKind::spin: SwitchToThread(); break;
    case GateKind::observation:
        // OBS_STDALLOC_INIT only caps an SDK request to allocate its own range.
        // With a caller-owned heap, the SDK already has the address and size.
        if (gate->argument != 25 || !context.X[1]) unsupported(0x10000 | gate->argument);
        break;
    }
    context.Pc = reinterpret_cast<uint64_t>(pc) + 4;
    return EXCEPTION_CONTINUE_EXECUTION;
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
    visit(memory_.alias());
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
    if (accessible_pages(stack(), address, size, write)) return true;
    for (const auto *module : modules_)
        for (const auto &region : module->regions())
            if ((!write || region.permission == 3) && accessible_pages(region, address, size, write)) return true;
    for (const auto &alias : stack_aliases_)
        if (accessible_pages(alias.view, address, size, write)) return true;
    return false;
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
    if (!count) {
        if (timeout < 0) return invalid_argument;
        return clock_.sleep(timeout) ? timed_out : result_not_implemented;
    }
    struct WaitHandles {
        std::array<HANDLE, MAXIMUM_WAIT_OBJECTS> native{};
        ~WaitHandles() { for (auto handle : native) if (handle) CloseHandle(handle); }
    } handles;
    {
        const std::lock_guard lock(svc_lock_);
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
    const DWORD status = WaitForMultipleObjects(count, handles.native.data(), FALSE, duration);
    if (status == WAIT_TIMEOUT) return timed_out;
    if (status >= WAIT_OBJECT_0 + count) return result_invalid_handle;
    r[1] = status - WAIT_OBJECT_0;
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
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    return {low, high - low, 0xb, 3};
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

void Invocation::svc(uint32_t number, uint64_t *r) noexcept
{
    const SvcTiming timing(number);
    const bool time_arbitration = timing.start.QuadPart && (number == 0x34 || number == 0x35);
    std::unique_lock lock(svc_lock_, std::defer_lock);
    if (number != 0x0b && number != 0x18) lock.lock();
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
    case 0x0b: // SleepThread
        if (!clock_.sleep(std::bit_cast<int64_t>(r[0]))) unsupported(number);
        break;
    case 0x0c: // GetThreadPriority
        r[0] = get_thread_info(static_cast<uint32_t>(r[1]), 0, r[1]);
        break;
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
        if (time_arbitration) {
            QueryPerformanceCounter(&validated);
            guest_timing.arb_service_lock += locked.QuadPart - timing.start.QuadPart;
            guest_timing.arb_validation += validated.QuadPart - locked.QuadPart;
        }
        lock.unlock();
        r[0] = arbitration_.dispatch(number, r, static_cast<uint32_t>(priority));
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
        case 6: case 21: r[1] = std::min(memory_.capacity(), default_app_pool); break;
        case 7: case 22: r[1] = module_bytes_ + memory_.committed_heap_size(); break;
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
        case 16: case 17: r[1] = 0; break; // No separate Horizon system-resource pool.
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

static uint64_t invoke_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity,
                           uint64_t tick_hz, bool game)
{
    if (prefixes.empty()) throw std::invalid_argument("A Windows NSO entry module is required");
    ThreadSlots slots;
    AddressSpace memory(heap_capacity);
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
        const auto accounts = windows_account_imports();
        host_imports.insert(host_imports.end(), accounts.begin(), accounts.end());
        const auto audio = windows_audio_imports();
        host_imports.insert(host_imports.end(), audio.begin(), audio.end());
        const auto hid_trace = windows_hid_trace_imports();
        host_imports.insert(host_imports.end(), hid_trace.begin(), hid_trace.end());
        host_imports.push_back({"_ZN2nn2os14FlushDataCacheEPKvm",
                                reinterpret_cast<uint64_t>(flush_guest_data_cache)});
        // Keep play reporting local, as the other hosts do in hle_offline.c.
        host_imports.push_back({"_ZN2nn5prepo10PlayReport4SaveEv",
                                reinterpret_cast<uint64_t>(finish_offline_play_report)});
        host_imports.push_back({"_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE",
                                reinterpret_cast<uint64_t>(finish_offline_user_play_report)});
        host_imports.push_back({"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",
                                reinterpret_cast<uint64_t>(Invocation::guest_get_shared_fonts)});
    }
    for (auto *module : modules) module->link(modules, host_imports);
    Invocation invocation(modules, slots, memory, tick_hz);
    return invocation.run(game);
}

uint64_t run_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz)
{
    return invoke_nso(prefixes, heap_capacity, tick_hz, false);
}

void boot_nso_game(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz)
{
    static_cast<void>(invoke_nso(prefixes, heap_capacity, tick_hz, true));
}

bool windows_guest_readable(uint64_t address, uint64_t size) noexcept
{
    return active && active->accessible(address, size, false);
}

void windows_guest_frame_timing() noexcept
{
    if (!guest_timing.enabled || ++guest_timing.frames < 120) return;
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    FILETIME creation, exit, kernel, user;
    if (GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) {
        const auto ticks = [](FILETIME time) { return uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime; };
        const auto cpu = ticks(kernel) + ticks(user);
        if (guest_timing.cpu) std::printf("[timing] Guest main CPU %.2f ms/frame, SVC wall time per frame:",
                                       (cpu - guest_timing.cpu) / 1200000.0);
        else std::printf("[timing] First guest main CPU interval, SVC wall time per frame:");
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
        std::puts("");
        std::fflush(stdout);
    }
    guest_timing.frames = 0;
    guest_timing.calls.fill(0);
    guest_timing.time.fill(0);
    guest_timing.arb_service_lock = guest_timing.arb_validation = 0;
}

bool windows_guest_writable(uint64_t address, uint64_t size) noexcept
{
    return active && active->accessible(address, size, true);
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
