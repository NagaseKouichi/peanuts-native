#pragma once

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PLAT_APPLE 0
#define DM_GAME_MOVIE_NV12_COLORSPACE 0
#define LOG(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#define die(...) do { fprintf(stderr, "[RED] "); LOG(__VA_ARGS__); _Exit(42); } while (0)

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { const char *name; uintptr_t address; } movie_import;
const movie_import *windows_movie_imports(size_t *count);
#define HLE_FORCE(mangled, why, ret, cname, ...) \
    static ret cname(__VA_ARGS__); \
    static const movie_import movie_import_##cname __attribute__((section(".movie$m"), used)) = \
        {mangled, (uintptr_t)cname}; \
    static ret cname(__VA_ARGS__)

void *guest_sym(const char *name);
int dm_guest_unmapped(uintptr_t address, size_t size);
int plat_mem_read(uint64_t address, void *out, size_t size);
uint64_t now_ns(void);
int nvn_host_write_texture(const void *texture, const void *source, int width, int height,
                           size_t row, int *texture_width, int *texture_height);
int nvn_host_signal_sync(void *sync);
void *dm_guest_thread_spawn(void (*entry)(void *), void *arg, int priority, size_t stack_size);
void dm_host_lock(pthread_mutex_t *mutex);

typedef int plat_qos_t;
void dm_host_helper_qos(plat_qos_t qos);
enum { PLAT_QOS_USER_INITIATED };
static inline void plat_thread_set_name(const char *name) { pthread_setname_np(pthread_self(), name); }
static inline void dm_host_mutex_lock(pthread_mutex_t *lock) { pthread_mutex_lock(lock); }
static inline int plat_cond_timedwait_rel(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *delay)
{
    struct timespec deadline;
    timespec_get(&deadline, TIME_UTC);
    deadline.tv_sec += delay->tv_sec;
    deadline.tv_nsec += delay->tv_nsec;
    if (deadline.tv_nsec >= 1000000000L) {
        ++deadline.tv_sec;
        deadline.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(cond, mutex, &deadline);
}

#ifdef __cplusplus
}
#endif
