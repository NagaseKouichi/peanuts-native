#include "movie_platform.h"
#include "horizon.h"

#include <windows.h>

extern "C" {
static const movie_import movie_import_start __attribute__((section(".movie$a"), used)) = {};
static const movie_import movie_import_end __attribute__((section(".movie$z"), used)) = {};

const movie_import *windows_movie_imports(size_t *count)
{
    const auto start = reinterpret_cast<uintptr_t>(&movie_import_start) + sizeof(movie_import);
    const auto end = reinterpret_cast<uintptr_t>(&movie_import_end);
    *count = (end - start) / sizeof(movie_import);
    return reinterpret_cast<const movie_import *>(start);
}

void *guest_sym(const char *name)
{
    if (std::string_view(name).starts_with("_ZTV"))
        return reinterpret_cast<void *>(windows_guest_data_symbol(name));
    return reinterpret_cast<void *>(windows_guest_symbol(name));
}

// Movie output may exceed a reported capacity only when the complete
// destination is mapped and writable by the guest.
int dm_guest_unmapped(uintptr_t address, size_t size)
{
    return !windows_guest_writable(address, size);
}

int plat_mem_read(uint64_t address, void *out, size_t size)
{
    if (!windows_guest_readable(address, size)) return -1;
    std::memcpy(out, reinterpret_cast<const void *>(address), size);
    return 0;
}

uint64_t now_ns(void)
{
    LARGE_INTEGER frequency{}, time{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&time);
    constexpr uint64_t second = 1000000000;
    const uint64_t ticks = time.QuadPart, rate = frequency.QuadPart;
    return ticks / rate * second + ticks % rate * second / rate;
}

void *dm_guest_thread_spawn(void (*entry)(void *), void *arg, int priority, size_t stack_size)
{
    const auto allocate = reinterpret_cast<void *(*)(size_t)>(guest_sym("malloc"));
    const auto release = reinterpret_cast<void (*)(void *)>(guest_sym("free"));
    using Create = uint32_t (*)(void *, void (*)(void *), void *, void *, size_t, int);
    const auto create = reinterpret_cast<Create>(guest_sym("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi"));
    const auto start = reinterpret_cast<void (*)(void *)>(guest_sym("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE"));
    if (!allocate || !release || !create || !start) die("Movie decoder thread API is unavailable");
    constexpr size_t page = 4096, thread_size = 0x200;
    auto *thread = allocate(stack_size + page + thread_size);
    if (!thread) die("Cannot allocate the movie decoder thread");
    std::memset(thread, 0, thread_size);
    const auto stack = (reinterpret_cast<uintptr_t>(thread) + thread_size + page - 1) & ~(page - 1);
    if (create(thread, entry, arg, reinterpret_cast<void *>(stack), stack_size, priority)) {
        release(thread);
        die("Cannot start the movie decoder thread");
    }
    start(thread);
    return thread;
}

void dm_host_lock(pthread_mutex_t *mutex) { pthread_mutex_lock(mutex); }
void dm_host_helper_qos(plat_qos_t) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); }
}
