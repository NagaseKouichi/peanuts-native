// PEANUTS: pause barrier for detached vk-prewarm workers during pp_prepare() (dm/gfx/vk_android/vka_pwquiesce.h; vka_pso.c)
#include <stdio.h>
#include <unistd.h>
#include "../../gfx/vk_android/vka_pwquiesce.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct {
    vka_pwq *q;
    _Atomic int *skip;
    _Atomic int *active_builds;
    _Atomic int *dropping;
    _Atomic int *overlap_violations;
    _Atomic int *keys_done;
    int total_keys;
    int build_us;
} worker_ctx;

static void *sim_worker(void *arg) {
    worker_ctx *c = (worker_ctx *)arg;
    for (int i = 0; i < c->total_keys; i++) {
        if (c->skip && atomic_load(c->skip)) break;
        vka_pwq_worker_yield(c->q, c->skip);
        if (!vka_pwq_worker_enter(c->q, c->skip)) break;
        int cur = atomic_fetch_add(c->active_builds, 1) + 1;
        if (atomic_load(c->dropping) || cur < 1) atomic_fetch_add(c->overlap_violations, 1);
        usleep((useconds_t)c->build_us);
        if (atomic_load(c->dropping)) atomic_fetch_add(c->overlap_violations, 1);
        atomic_fetch_sub(c->active_builds, 1);
        vka_pwq_worker_leave(c->q);
        atomic_fetch_add(c->keys_done, 1);
    }
    return NULL;
}

typedef struct {
    vka_pwq *q;
    _Atomic int *skip;
    _Atomic int *entered;
    _Atomic int *release;
    _Atomic int *result;
} hold_ctx;

static void *hold_worker(void *arg) {
    hold_ctx *h = (hold_ctx *)arg;
    int ok = vka_pwq_worker_enter(h->q, h->skip);
    atomic_store(h->result, ok);
    atomic_store(h->entered, 1);
    if (ok) {
        while (!atomic_load(h->release)) usleep(1000);
        vka_pwq_worker_leave(h->q);
    }
    return NULL;
}

int main(void) {
    // 1. Unpaused fast path
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 0;
        vka_pwq_worker_yield(&q, &skip);
        int ok = vka_pwq_worker_enter(&q, &skip);
        CHECK(ok == 1 && q.in_build == 1, "unpaused enter: ok=%d in_build=%d", ok, q.in_build);
        vka_pwq_worker_leave(&q);
        CHECK(q.in_build == 0, "unpaused leave: in_build=%d", q.in_build);
    }

    // 2. Detached workers paused during pp_prepare, quiesced for drop, then resumed
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 0, active = 0, dropping = 0, violations = 0, done = 0;
        worker_ctx ctx = {&q, &skip, &active, &dropping, &violations, &done, 40, 2000};
        pthread_t th[4];
        for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, sim_worker, &ctx);

        usleep(10000); // let workers start
        vka_pwq_pause(&q);
        usleep(10000); // simulate pp_prepare running while workers are paused

        int quiesced = vka_pwq_wait_quiesced(&q, &skip);
        CHECK(quiesced == 1, "expected quiesced=1");

        atomic_store(&dropping, 1);
        for (int s = 0; s < 10; s++) {
            if (atomic_load(&active) != 0) atomic_fetch_add(&violations, 1);
            usleep(1000);
        }
        int done_at_drop = atomic_load(&done);
        atomic_store(&dropping, 0);

        vka_pwq_resume(&q);
        for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);

        CHECK(done_at_drop < 160, "workers should pause rather than drain all 160 keys (done_at_drop=%d)", done_at_drop);
        CHECK(atomic_load(&done) == 160, "all 160 keys should finish after resume (done=%d)", atomic_load(&done));
        CHECK(atomic_load(&violations) == 0, "overlap violations=%d", atomic_load(&violations));
        CHECK(q.in_build == 0, "in_build=%d", q.in_build);
    }

    // 3. Play anyway (skip) while a worker holds an in-flight build
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 0, entered = 0, release = 0, res = -1;
        hold_ctx h = {&q, &skip, &entered, &release, &res};
        pthread_t th;
        pthread_create(&th, NULL, hold_worker, &h);
        while (!atomic_load(&entered)) usleep(1000);
        CHECK(atomic_load(&res) == 1, "worker should have entered");

        vka_pwq_pause(&q);
        atomic_store(&skip, 1);
        vka_pwq_wake(&q);
        int quiesced = vka_pwq_wait_quiesced(&q, &skip);
        CHECK(quiesced == 0, "skip during in-flight build should return 0 (got %d)", quiesced);

        vka_pwq_resume(&q);
        atomic_store(&release, 1);
        pthread_join(th, NULL);
        CHECK(q.in_build == 0, "in_build=%d after release", q.in_build);
    }

    // 4. Worker parked in worker_enter wakes and returns 0 when skip is set
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 0, entered = 0, release = 1, res = -1;
        vka_pwq_pause(&q);
        hold_ctx h = {&q, &skip, &entered, &release, &res};
        pthread_t th;
        pthread_create(&th, NULL, hold_worker, &h);
        usleep(10000);
        CHECK(!atomic_load(&entered), "worker should stay parked while paused");

        atomic_store(&skip, 1);
        vka_pwq_wake(&q);
        pthread_join(th, NULL);
        CHECK(atomic_load(&entered) == 1 && atomic_load(&res) == 0, "parked worker should return 0 on skip (res=%d)", atomic_load(&res));
        CHECK(q.in_build == 0, "in_build=%d", q.in_build);
    }

    // 5. skip == 1 when in_build == 0 still returns 1 (drop still runs)
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 1;
        vka_pwq_pause(&q);
        int quiesced = vka_pwq_wait_quiesced(&q, &skip);
        CHECK(quiesced == 1, "in_build==0 should return 1 even with skip=1 (got %d)", quiesced);
        vka_pwq_resume(&q);
    }

    // 6. 20-round multi-threaded stress test
    {
        vka_pwq q = VKA_PWQ_INIT;
        _Atomic int skip = 0, active = 0, dropping = 0, violations = 0, done = 0;
        worker_ctx ctx = {&q, &skip, &active, &dropping, &violations, &done, 100, 500};
        pthread_t th[4];
        for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, sim_worker, &ctx);

        for (int r = 0; r < 20; r++) {
            usleep(1000);
            vka_pwq_pause(&q);
            int quiesced = vka_pwq_wait_quiesced(&q, &skip);
            CHECK(quiesced == 1, "round %d quiesced=%d", r, quiesced);
            atomic_store(&dropping, 1);
            if (atomic_load(&active) != 0) atomic_fetch_add(&violations, 1);
            usleep(500);
            if (atomic_load(&active) != 0) atomic_fetch_add(&violations, 1);
            atomic_store(&dropping, 0);
            vka_pwq_resume(&q);
        }
        for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
        CHECK(atomic_load(&done) == 400, "stress done=%d", atomic_load(&done));
        CHECK(atomic_load(&violations) == 0, "stress violations=%d", atomic_load(&violations));
    }

    printf("t_android_pwquiesce: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
