// The completion thread's sleep and the replay's wake for a new fence (vka_dev.c completion_main and vka_fence_post), both under the fences' mutex. The wake, a
// futex call, is made only while the completion thread sleeps: made at every submission, it was most of vka_fence_post's ~14 % of the replay thread in Rhythm Heaven
// Groove's RPG mode (24 to 46 submissions a frame). A completion thread at work reads the submitted count under the mutex before it sleeps again, so no fence is missed.
#pragma once
#include <pthread.h>
#include <stdint.h>

// The completion thread, holding mu: sleeps while every submitted fence is done; *idle is set while it sleeps
static inline void vkcw_sleep(pthread_cond_t *cv, pthread_mutex_t *mu, int *idle, const uint64_t *done, const uint64_t *submitted) {
    while (*done >= *submitted) { *idle = 1; pthread_cond_wait(cv, mu); *idle = 0; }
}
// The replay, holding mu, after raising the submitted count: wakes the completion thread only if it sleeps. Returns whether it woke it
static inline int vkcw_wake(pthread_cond_t *cv, int idle) {
    if (idle) pthread_cond_broadcast(cv);
    return idle;
}
