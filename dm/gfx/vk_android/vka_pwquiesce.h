// PEANUTS: pause barrier for detached vk-prewarm workers during pp_prepare() (vka_pwquiesce.h; vka_pso.c).
// Free of Vulkan so dm/host/tests/t_android_pwquiesce.c can test it on the host.
// While pp_prepare() runs, detached pw_main workers park before starting a new build (or yield between keys),
// wait for at most any single already-in-flight build to leave, let vka_shader_drop_modules() run safely before
// guest() starts, and then resume pw_main in the background.
#ifndef VKA_PWQUIESCE_H
#define VKA_PWQUIESCE_H
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int paused;    // 1 while pp_prepare() wants detached pw_main workers parked
    int in_build;  // pw_main workers currently inside sw_tf_make / cs_obtain / gfx_obtain
} vka_pwq;

#define VKA_PWQ_INIT { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0 }

static inline void vka_pwq_wait20_(vka_pwq *q) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 20000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&q->cv, &q->mu, &ts);
}

static inline void vka_pwq_wake(vka_pwq *q) {
    pthread_mutex_lock(&q->mu);
    pthread_cond_broadcast(&q->cv);
    pthread_mutex_unlock(&q->mu);
}

static inline void vka_pwq_worker_yield(vka_pwq *q, const _Atomic int *skip) {
    pthread_mutex_lock(&q->mu);
    while (q->paused && !(skip && atomic_load(skip))) vka_pwq_wait20_(q);
    pthread_mutex_unlock(&q->mu);
}

static inline int vka_pwq_worker_enter(vka_pwq *q, const _Atomic int *skip) {
    pthread_mutex_lock(&q->mu);
    while (q->paused) {
        if (skip && atomic_load(skip)) {
            pthread_mutex_unlock(&q->mu);
            return 0;
        }
        vka_pwq_wait20_(q);
    }
    q->in_build++;
    pthread_mutex_unlock(&q->mu);
    return 1;
}

static inline void vka_pwq_worker_leave(vka_pwq *q) {
    pthread_mutex_lock(&q->mu);
    q->in_build--;
    if (!q->in_build && q->paused) pthread_cond_broadcast(&q->cv);
    pthread_mutex_unlock(&q->mu);
}

static inline void vka_pwq_pause(vka_pwq *q) {
    pthread_mutex_lock(&q->mu);
    q->paused = 1;
    pthread_mutex_unlock(&q->mu);
}

// Wait until no pw_main worker is inside a build. Returns 1 if quiesced (even if *skip is set
// when in_build == 0), or 0 if *skip became non-zero while a build was still in flight.
static inline int vka_pwq_wait_quiesced(vka_pwq *q, const _Atomic int *skip) {
    pthread_mutex_lock(&q->mu);
    while (q->in_build > 0) {
        if (skip && atomic_load(skip)) {
            pthread_mutex_unlock(&q->mu);
            return 0;
        }
        vka_pwq_wait20_(q);
    }
    pthread_mutex_unlock(&q->mu);
    return 1;
}

static inline void vka_pwq_resume(vka_pwq *q) {
    pthread_mutex_lock(&q->mu);
    q->paused = 0;
    pthread_cond_broadcast(&q->cv);
    pthread_mutex_unlock(&q->mu);
}
#endif
