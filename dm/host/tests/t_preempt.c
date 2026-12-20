// Start/wake-to-run ordering through real thread SVCs. Suspend the child pthread
// to model a host dispatch delay: it is guest-runnable as soon as StartThread or
// a signal makes it ready, even though Mach still reports it stopped. Its payload
// must precede the lower-priority caller's return, including delays over 5 ms.
#include "../hle_thread.c"
#include <assert.h>
#include <unistd.h>

static thr_t worker;
static uint32_t event_read, event_write;
static _Atomic int payload;
static unsigned dispatch_us;
static _Atomic uint32_t mutex_word, condition_key;
static uint32_t main_handle;
static int wait_kind;
static _Atomic int worker_host_work;
static int worker_ready;

// FFT's SDK auto-clear event wakes one condition waiter. Its private worker
// queues cannot influence the kernel's priority/FIFO selection.
static thr_t fifo_workers[3];
static _Atomic int fifo_done;
static void *fifo_wait(void *arg) {
    thr_t *t = arg;
    pthread_setspecific(g_keythr, t);
    atomic_store(&mutex_word, t->handle);
    uint64_t r[32] = {(uint64_t)&mutex_word, (uint64_t)&condition_key, t->handle, (uint64_t)-1};
    svc_thread(0x1C, r);
    assert(r[0] == 0 && atomic_load(&mutex_word) == t->handle);
    r[0] = (uint64_t)&mutex_word; svc_thread(0x1B, r);
    atomic_fetch_add(&fifo_done, 1);
    thread_exit(t);
    return NULL;
}
static void condition_order(void) {
    pthread_t threads[3];
    atomic_store(&mutex_word, 0); atomic_store(&condition_key, 0); atomic_store(&fifo_done, 0);
    for (int i = 0; i < 3; i++) {
        thr_t *t = &fifo_workers[i]; memset(t, 0, sizeof *t);
        pthread_cond_init(&t->cv, NULL); pthread_cond_init(&t->pcv, NULL);
        t->started = 1; t->prio = i == 2 ? 45 : 46; t->core = 0; t->mask = 7;
        pthread_mutex_lock(&G);
        t->handle = h_new(O_THREAD, t); t->all = g_all; g_all = t;
        pthread_mutex_unlock(&G);
        assert(!pthread_create(&threads[i], NULL, fifo_wait, t));
        for (;;) {
            pthread_mutex_lock(&G); int waiting = t->wkind == 2; pthread_mutex_unlock(&G);
            if (waiting) break;
            usleep(100);
        }
    }
    int expected[] = {2, 0, 1}; // priority first, then registration order
    for (int i = 0; i < 3; i++) {
        atomic_store(&mutex_word, main_handle);
        uint64_t r[32] = {(uint64_t)&condition_key, 1}; svc_thread(0x1D, r);
        pthread_mutex_lock(&G);
        assert(fifo_workers[expected[i]].wkind == 1);
        assert(atomic_load(&mutex_word) == (main_handle | WAITERS_BIT));
        pthread_mutex_unlock(&G);
        r[0] = (uint64_t)&mutex_word; svc_thread(0x1B, r);
        while (atomic_load(&fifo_done) != i + 1) usleep(100);
    }
    assert(atomic_load(&condition_key) == 0);
    for (int i = 2; i >= 0; i--) {
        thr_t *t = &fifo_workers[i]; pthread_join(threads[i], NULL);
        pthread_mutex_lock(&G); assert(g_all == t); g_all = t->all;
        g_h[t->handle - 0x1000].type = O_FREE; g_h[t->handle - 0x1000].obj = NULL;
        pthread_mutex_unlock(&G);
        pthread_cond_destroy(&t->cv); pthread_cond_destroy(&t->pcv);
    }
    puts("PASS: condition waiters selected by priority, then FIFO; mutex reacquired before return");
}

static void *work(void *arg) {
    (void)arg;
    pthread_setspecific(g_keythr, &worker);
    worker.mport = pthread_mach_thread_np(pthread_self());
    if (wait_kind == 0) {
        pthread_mutex_lock(&G);
        worker_ready = 1;
        while (!worker.started) pthread_cond_wait(&worker.cv, &G);
        pthread_mutex_unlock(&G);
    }
    uint32_t handle = event_read; uint64_t r[32] = {0};
    if (wait_kind == 4) {
        r[1] = (uint64_t)&handle; r[2] = 1; r[3] = (uint64_t)-1;
        svc_thread(0x18, r);
    } else if (wait_kind == 2) {
        atomic_store(&mutex_word, worker.handle);
        r[0] = (uint64_t)&mutex_word; r[1] = (uint64_t)&condition_key;
        r[2] = worker.handle; r[3] = (uint64_t)-1;
        svc_thread(0x1C, r);
    } else if (wait_kind == 1) {
        r[0] = main_handle; r[1] = (uint64_t)&mutex_word; r[2] = worker.handle;
        svc_thread(0x1A, r);
    }
    assert(r[0] == 0);
    atomic_store(&payload, 1);
    usleep(1000);   // dispatching the work is insufficient: its teardown must finish too
    atomic_store(&payload, 2);
    thread_exit(&worker);
    return NULL;
}
static void *dispatch(void *arg) {
    (void)arg;
    usleep(dispatch_us);
    assert(thread_resume(worker.mport) == KERN_SUCCESS);
    return NULL;
}
static int delayed_wake(unsigned delay, int kind, int exclusion) {
    uint64_t r[32] = {0};
    svc_thread(0x45, r); assert(r[0] == 0);
    event_write = r[1]; event_read = r[2];
    memset(&worker, 0, sizeof worker);
    pthread_cond_init(&worker.cv, NULL); pthread_cond_init(&worker.pcv, NULL);
    worker.started = kind != 0; worker.prio = 30; worker.core = 0; worker.mask = 1;
    if (exclusion == 1) worker.prio = 44;   // equal priority
    if (exclusion == 2) worker.core = 1, worker.mask = 2;   // another guest core
    if (exclusion == 3) worker.mask = 7;   // can run on another guest core
    if (exclusion == 4) worker.host_owned = 1;   // host helper, no guest core
    if (exclusion == 5) worker.pause_req = 1;   // guest suspension
    if (exclusion == 6) { worker_host_work = 1; worker.host_work = &worker_host_work; }   // host GPU work
    thr_t *self = pthread_getspecific(g_keythr); uint64_t self_mask = self->mask;
    if (exclusion == 7) self->mask = 5;   // the signaller can run on another guest core (Batman: Arkham Knight's job workers, mask 0x5)
    pthread_mutex_lock(&G);
    worker.handle = h_new(O_THREAD, &worker); worker.all = g_all; g_all = &worker;
    pthread_mutex_unlock(&G);
    atomic_store(&payload, 0);
    atomic_store(&mutex_word, main_handle | WAITERS_BIT); atomic_store(&condition_key, 0);
    wait_kind = kind;
    worker_ready = 0;
    pthread_t w, d; assert(!pthread_create(&w, NULL, work, NULL));
    for (;;) {
        pthread_mutex_lock(&G); int waiting = kind == 0 ? worker_ready : worker.wkind == kind; pthread_mutex_unlock(&G);
        if (waiting) break;
        usleep(100);
    }
    assert(thread_suspend(worker.mport) == KERN_SUCCESS);
    dispatch_us = delay; assert(!pthread_create(&d, NULL, dispatch, NULL));
    if (kind == 0) { r[0] = worker.handle; svc_thread(0x09, r); }
    else if (kind == 4) { r[0] = event_write; svc_thread(0x11, r); }
    else if (kind == 2) { r[0] = (uint64_t)&condition_key; r[1] = 1; svc_thread(0x1D, r); }
    else { r[0] = (uint64_t)&mutex_word; svc_thread(0x1B, r); }
    assert(r[0] == 0);
    self->mask = self_mask;
    pthread_mutex_lock(&G); int ordered = atomic_load(&payload) == 2 && worker.exited; pthread_mutex_unlock(&G);
    pthread_join(d, NULL); pthread_join(w, NULL);
    pthread_mutex_lock(&G); g_all = worker.all;
    unsigned slot = worker.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&worker.cv); pthread_cond_destroy(&worker.pcv);
    r[0] = event_read; svc_thread(0x16, r);
    r[0] = event_write; svc_thread(0x16, r);
    int ok = exclusion ? !ordered : ordered;
    printf("%s: wait kind %d, dispatch delay %u us, exclusion %d, payload before signaller returns %d\n", ok ? "PASS" : "FAIL", kind, delay, exclusion, ordered);
    return ok;
}
// The scope of a handoff: the threads the signaller's wake made runnable, and those they wake in turn, each until it blocks.
// A busy higher-priority peer of the core that the signaller never woke must not hold it (issue #247: Tears of the Kingdom's
// boot thread waited for its core's busy loaders at every wake; issue #259: Tropical Freeze's job thread for pollers).
static thr_t scope_peer[3];
static uint32_t scope_ev[2][2];   // [event][write, read]
static _Atomic int scope_payload, scope_release;
static thr_t *scope_new(thr_t *t, int prio) {
    memset(t, 0, sizeof *t);
    pthread_cond_init(&t->cv, NULL); pthread_cond_init(&t->pcv, NULL);
    t->started = 1; t->prio = prio; t->core = 0; t->mask = 1;
    pthread_mutex_lock(&G); t->handle = h_new(O_THREAD, t); t->all = g_all; g_all = t; pthread_mutex_unlock(&G);
    return t;
}
static void scope_free(thr_t *t) {
    pthread_mutex_lock(&G);
    for (thr_t **p = &g_all; *p; p = &(*p)->all) if (*p == t) { *p = t->all; break; }
    g_h[t->handle - 0x1000].type = O_FREE; g_h[t->handle - 0x1000].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t->cv); pthread_cond_destroy(&t->pcv);
}
static void scope_wait(int ev) { uint32_t h = scope_ev[ev][1]; uint64_t r[32] = {0, (uint64_t)&h, 1, (uint64_t)-1}; svc_thread(0x18, r); assert(r[0] == 0); }
static void scope_signal(int ev) { uint64_t r[32] = {scope_ev[ev][0]}; svc_thread(0x11, r); assert(r[0] == 0); }
static void *scope_worker(void *arg) {   // waits on event 1, then finishes its payload (1 ms of host work) and exits
    thr_t *t = arg; pthread_setspecific(g_keythr, t);
    scope_wait(1);
    atomic_store(&scope_payload, 1); usleep(1000); atomic_store(&scope_payload, 2);
    thread_exit(t); return NULL;
}
static void *scope_dispatcher(void *arg) {   // waits on event 0, wakes the worker (its equal priority: no handoff of its own) and exits
    thr_t *t = arg; pthread_setspecific(g_keythr, t);
    scope_wait(0); scope_signal(1);
    thread_exit(t); return NULL;
}
static void *scope_any_yield(void *arg) {   // waits on event 1, then yields to any thread (-2) until the signaller has returned
    thr_t *t = arg; pthread_setspecific(g_keythr, t);
    scope_wait(1);
    atomic_store(&scope_payload, 1);
    while (!atomic_load(&scope_release)) { uint64_t r[32] = {(uint64_t)-2}; svc_thread(0x0B, r); }
    thread_exit(t); return NULL;
}
static pthread_mutex_t scope_mu = PTHREAD_MUTEX_INITIALIZER;   // a host lock the signaller holds across its signal (hle_movie.c: the decoder's dmu)
static void *scope_host_lock(void *arg) {   // waits on event 1, then waits for the host lock, finishes its payload and exits
    thr_t *t = arg; pthread_setspecific(g_keythr, t);
    scope_wait(1);
    atomic_store(&scope_payload, 1);
    dm_host_lock(&scope_mu); atomic_store(&scope_payload, 2); pthread_mutex_unlock(&scope_mu);
    thread_exit(t); return NULL;
}
static void scope_until_waiting(thr_t *t) {
    for (;;) { pthread_mutex_lock(&G); int w = t->wkind == 4; pthread_mutex_unlock(&G); if (w) break; usleep(100); }
}
// kind 0: a busy unrelated peer and one woken worker; 1: a dispatcher that wakes the worker; 2: a woken thread that yields to any thread;
// 3: a woken thread that waits for a host lock the signaller holds (it never returned before that wait counted as blocked)
static int handoff_scope(int kind) {
    for (int e = 0; e < 2; e++) { uint64_t r[32] = {0}; svc_thread(0x45, r); assert(r[0] == 0); scope_ev[e][0] = r[1]; scope_ev[e][1] = r[2]; }
    atomic_store(&scope_payload, 0); atomic_store(&scope_release, 0);
    thr_t *busy = scope_new(&scope_peer[0], 30);   // runnable in guest code the whole time, woken by nobody
    thr_t *w = scope_new(&scope_peer[1], 30), *d = kind == 1 ? scope_new(&scope_peer[2], 30) : NULL;
    pthread_t pw, pd;
    assert(!pthread_create(&pw, NULL, kind == 2 ? scope_any_yield : kind == 3 ? scope_host_lock : scope_worker, w)); scope_until_waiting(w);
    if (d) { assert(!pthread_create(&pd, NULL, scope_dispatcher, d)); scope_until_waiting(d); }
    if (kind == 3) pthread_mutex_lock(&scope_mu);
    scope_signal(d ? 0 : 1);
    pthread_mutex_lock(&G); int payload = atomic_load(&scope_payload), done = w->exited; pthread_mutex_unlock(&G);
    if (kind == 3) pthread_mutex_unlock(&scope_mu);
    atomic_store(&scope_release, 1);
    pthread_join(pw, NULL); if (d) pthread_join(pd, NULL);
    if (d) scope_free(d);
    scope_free(w); scope_free(busy);
    for (int e = 0; e < 2; e++) for (int i = 0; i < 2; i++) { uint64_t r[32] = {scope_ev[e][i]}; svc_thread(0x16, r); }
    int ok = kind >= 2 ? payload == 1 : payload == 2 && done;
    static const char *what[] = {"woken worker beside a busy unrelated peer", "worker woken by the woken dispatcher", "woken thread yielding to any thread",
                                 "woken thread waiting for the signaller's host lock"};
    printf("%s: handoff scope, %s: signaller returned, payload %d, worker exited %d\n", ok ? "PASS" : "FAIL", what[kind], payload, done);
    return ok;
}
static pthread_mutex_t native_mutex = PTHREAD_MUTEX_INITIALIZER;
static void *native_wait_worker(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    scope_wait(1);
    atomic_store(&scope_payload, 1);
    assert(!dm_host_mutex_lock(&native_mutex));
    assert(dm_host_work == 0);
    atomic_store(&scope_payload, 2);
    pthread_mutex_unlock(&native_mutex);
    thread_exit(t); return NULL;
}
static int native_wait_handoff(void) {
    uint64_t r[32] = {0}; svc_thread(0x45, r); assert(r[0] == 0);
    scope_ev[1][0] = r[1]; scope_ev[1][1] = r[2];
    atomic_store(&scope_payload, 0);
    thr_t *w = scope_new(&scope_peer[1], 30);
    pthread_mutex_lock(&native_mutex);
    pthread_t pw; assert(!pthread_create(&pw, NULL, native_wait_worker, w)); scope_until_waiting(w);
    scope_signal(1);   // must return when the higher-priority peer blocks on this caller's native mutex
    int blocked = atomic_load(&scope_payload) == 1;
    pthread_mutex_unlock(&native_mutex);
    pthread_join(pw, NULL); int finished = atomic_load(&scope_payload) == 2;
    scope_free(w);
    for (int i = 0; i < 2; i++) { r[0] = scope_ev[1][i]; svc_thread(0x16, r); }
    printf("%s: native mutex wait releases the signaller, then the worker finishes after unlock\n", blocked && finished ? "PASS" : "FAIL");
    return blocked && finished;
}
static pthread_t native_join_target;
static _Atomic int native_join_release;
static void *native_join_helper(void *arg) {
    (void)arg;
    while (!atomic_load(&native_join_release)) usleep(100);
    return &native_join_release;
}
static void *native_join_worker(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    scope_wait(1);
    atomic_store(&scope_payload, 1);
    void *result = NULL;
    assert(!dm_host_thread_join(native_join_target, &result));
    assert(result == &native_join_release && dm_host_work == 0);
    atomic_store(&scope_payload, 2);
    thread_exit(t); return NULL;
}
static void *native_join_nested_helper(void *arg) {
    _Atomic int *depth = arg;
    while (atomic_load(depth) != 2) usleep(100);
    return arg;
}
static int native_join_handoff(void) {
    uint64_t r[32] = {0}; svc_thread(0x45, r); assert(r[0] == 0);
    scope_ev[1][0] = r[1]; scope_ev[1][1] = r[2];
    atomic_store(&scope_payload, 0); atomic_store(&native_join_release, 0);
    assert(!pthread_create(&native_join_target, NULL, native_join_helper, NULL));
    thr_t *w = scope_new(&scope_peer[1], 30);
    pthread_t pw; assert(!pthread_create(&pw, NULL, native_join_worker, w)); scope_until_waiting(w);
    scope_signal(1);   // must return while the higher-priority peer joins a native helper gated by this caller
    int blocked = atomic_load(&scope_payload) == 1 && atomic_load(w->host_work) == 1;
    atomic_store(&native_join_release, 1);
    pthread_join(pw, NULL); int finished = atomic_load(&scope_payload) == 2;
    scope_free(w);
    for (int i = 0; i < 2; i++) { r[0] = scope_ev[1][i]; svc_thread(0x16, r); }
    // The native helper observes the nested depth while join blocks; returning must retain the caller's outer scope.
    pthread_t nested; void *result = NULL;
    assert(dm_host_work == 0);
    dm_host_work++;
    assert(!pthread_create(&nested, NULL, native_join_nested_helper, &dm_host_work));
    assert(!dm_host_thread_join(nested, &result));
    int nesting = result == &dm_host_work && dm_host_work == 1;
    dm_host_work--;
    printf("%s: native join releases the signaller, returns the helper result and preserves nested host work\n", blocked && finished && nesting ? "PASS" : "FAIL");
    return blocked && finished && nesting;
}
// A started higher-priority worker whose first act is a service request (a file system call, a blocking IPC on Horizon) gives its core back, and its first request ends only after the
// starter is back in guest code. Digimon Story Cyber Sleuth's save manager sets a busy flag right after StartThread returns, and the worker clears it as its last act: with the starter
// held until the worker exited, the flag stayed set for good and every later slot read was refused. The worker reads the flag after its request, then clears it
static _Atomic int request_busy, request_seen;
static int request_calls;
static void *request_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    pthread_mutex_lock(&G); worker_ready = 1; while (!t->started) pthread_cond_wait(&t->cv, &G); pthread_mutex_unlock(&G);
    for (int i = 0; i < request_calls; i++) dm_thread_service_request();
    atomic_store(&request_seen, atomic_load(&request_busy));
    atomic_store(&request_busy, 0);
    atomic_store(&payload, 2);
    thread_exit(t); return NULL;
}
static int service_request_start(int calls) {
    static thr_t t; uint64_t r[32] = {0};
    memset(&t, 0, sizeof t);
    pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 30; t.core = 0; t.mask = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    request_calls = calls; worker_ready = 0;
    atomic_store(&request_busy, 0); atomic_store(&request_seen, 0); atomic_store(&payload, 0);
    pthread_t w; assert(!pthread_create(&w, NULL, request_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    r[0] = t.handle; svc_thread(0x09, r); assert(r[0] == 0);
    int held = atomic_load(&payload) == 2;   // the worker finished before the starter came back
    atomic_store(&request_busy, 1);          // the store the game makes after StartThread
    pthread_join(w, NULL);
    int seen = atomic_load(&request_seen), busy = atomic_load(&request_busy);
    pthread_mutex_lock(&G); g_all = t.all;
    unsigned slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);
    // Without a request the starter is held to the end, so the flag stays set (the old behaviour of every file system call); with one the worker sees the flag and clears it
    int ok = calls ? !held && seen == 1 && busy == 0 : held && seen == 0 && busy == 1;
    printf("%s: started worker with %d service requests: starter held to its end %d, worker saw the flag %d, flag afterwards %d\n", ok ? "PASS" : "FAIL", calls, held, seen, busy);
    return ok;
}
// PEANUTS begin: a long-lived worker on another core (like BotW's SaveMgrThread on core 1, prio 46) woken via SignalProcessWideKey + ArbitrateUnlock whose first
// save-mount request waits for its waker to return to guest code + the remaining 200 us post-wake window, while non-save requests preserve wake_by without waiting,
// stale wakes (>= 200 us), blocking sleeps, HLE event wakes, and thread-exit waits never stall (#299)
static uint32_t wake_lk, wake_cv;
static _Atomic int wake_done, wake_kept, wake_cleared;
static void *request_wake_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    st32((uint64_t)&wake_lk, t->handle);
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    dm_thread_service_request();   // non-save preamble must not consume wake_by
    pthread_mutex_lock(&G); atomic_store(&wake_kept, atomic_load(&t->wake_by) != NULL); pthread_mutex_unlock(&G);
    dm_thread_save_request();
    pthread_mutex_lock(&G); atomic_store(&wake_cleared, atomic_load(&t->wake_by) == NULL); pthread_mutex_unlock(&G);
    atomic_store(&request_seen, atomic_load(&request_busy));
    atomic_store(&request_busy, 0);
    atomic_store(&wake_done, 1);
    thread_exit(t); return NULL;
}
static int service_request_wake(void) {
    static thr_t t; uint64_t r[32] = {0};
    memset(&t, 0, sizeof t);
    pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0;
    atomic_store(&request_busy, 0); atomic_store(&request_seen, 0); atomic_store(&wake_done, 0);
    atomic_store(&wake_kept, 0); atomic_store(&wake_cleared, 0);
    pthread_t w; assert(!pthread_create(&w, NULL, request_wake_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r);
    r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r);
    { uint64_t s = now_ns(); while (now_ns() - s < 80000) {} }   // post-SVC guest instructions before publishing the busy flag (a spin: usleep overshoots 200 us on a loaded host)
    atomic_store(&request_busy, 1);   // the store the game makes right after SendMessageQueue returns
    pthread_join(w, NULL);
    int seen = atomic_load(&request_seen), busy = atomic_load(&request_busy), done = atomic_load(&wake_done);
    int kept = atomic_load(&wake_kept), cleared = atomic_load(&wake_cleared);
    pthread_mutex_lock(&G); g_all = t.all;
    unsigned slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);
    int ok = done && kept && cleared && seen == 1 && busy == 0;
    printf("%s: woken cross-core save worker: kept %d, cleared %d, worker saw the flag %d, flag afterwards %d\n", ok ? "PASS" : "FAIL", kept, cleared, seen, busy);
    return ok;
}
static uint64_t g_stale_ns, g_svc_ns;
static _Atomic int g_stale_kept, g_stale_cleared, g_sleep_cleared, g_samecore_seen;
static void *stale_wake_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    st32((uint64_t)&wake_lk, t->handle);
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    usleep(500);   // epoch moved well over 200 us ago: both calls must skip the 200 us sleep
    uint64_t a = now_ns(); dm_thread_service_request(); uint64_t b = now_ns();
    pthread_mutex_lock(&G); atomic_store(&g_stale_kept, atomic_load(&t->wake_by) != NULL); pthread_mutex_unlock(&G);
    dm_thread_save_request(); uint64_t c = now_ns();
    pthread_mutex_lock(&G); atomic_store(&g_stale_cleared, atomic_load(&t->wake_by) == NULL); pthread_mutex_unlock(&G);
    g_svc_ns = b - a; g_stale_ns = c - b;
    thread_exit(t); return NULL;
}
static void *samecore_save_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    st32((uint64_t)&wake_lk, t->handle);
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    dm_thread_save_request();   // main is still held inside 0x1B (hand_epoch unchanged): must release it, wait for hand_epoch, then wait 200 us
    atomic_store(&g_samecore_seen, atomic_load(&request_busy));
    atomic_store(&request_busy, 0);
    thread_exit(t); return NULL;
}
static void *sleep_clear_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    st32((uint64_t)&wake_lk, t->handle);
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    dm_thread_service_request();   // clears nhand but preserves wake_by
    r[0] = 50000; svc_thread(0x0B, r);   // blocking sleep must still clear wake_by
    pthread_mutex_lock(&G); atomic_store(&g_sleep_cleared, atomic_load(&t->wake_by) == NULL); pthread_mutex_unlock(&G);
    thread_exit(t); return NULL;
}
static void *exit_target_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    pthread_mutex_lock(&G); worker_ready = 1; while (!t->started) pthread_cond_wait(&t->cv, &G); pthread_mutex_unlock(&G);
    usleep(200);
    thread_exit(t); return NULL;
}
static uint32_t g_hle_er;
static _Atomic int g_hle_wake_seen, g_svcleave_seen;
static uint64_t g_reenter_ns;
static void *hle_wait_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = 0; r[1] = (uint64_t)&g_hle_er; r[2] = 1; r[3] = (uint64_t)-1ll;
    svc_thread(0x18, r);
    pthread_mutex_lock(&G);
    atomic_store(&g_hle_wake_seen, atomic_load(&t->wake_by) != NULL);
    pthread_mutex_unlock(&G);
    thread_exit(t); return NULL;
}
static void *svcleave_stall_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    dm_thread_service_request();
    dm_thread_save_request();
    atomic_store(&g_svcleave_seen, atomic_load(&request_busy));
    atomic_store(&request_busy, 0);
    thread_exit(t); return NULL;
}
static void *reenter_svc_work(void *arg) {
    thr_t *t = arg; pthread_setspecific(g_keythr, t); t->host_work = &dm_host_work;
    uint64_t r[32] = {0};
    pthread_mutex_lock(&G); worker_ready = 1; pthread_mutex_unlock(&G);
    r[0] = (uint64_t)&wake_lk; r[1] = (uint64_t)&wake_cv; r[2] = t->handle; r[3] = (uint64_t)-1ll;
    svc_thread(0x1C, r);
    st32((uint64_t)&wake_lk, 0);
    usleep(500);   // let main leave 0x1B and re-enter a blocking SVC
    dm_thread_service_request();
    uint64_t t0 = now_ns(); dm_thread_save_request(); g_reenter_ns = now_ns() - t0;
    thread_exit(t); return NULL;
}
static int save_request_narrowed_cases(void) {
    // 1. Stale wake (>= 200 us): dm_thread_service_request keeps wake_by, dm_thread_save_request clears it without sleeping
    static thr_t t; uint64_t r[32] = {0};
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0; g_svc_ns = 0; g_stale_ns = 0;
    atomic_store(&g_stale_kept, 0); atomic_store(&g_stale_cleared, 0);
    pthread_t w; assert(!pthread_create(&w, NULL, stale_wake_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r);
    r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r);
    pthread_join(w, NULL);
    pthread_mutex_lock(&G); g_all = t.all;
    unsigned slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);
    int fast_stale = atomic_load(&g_stale_kept) && atomic_load(&g_stale_cleared) && g_svc_ns < 150000 && g_stale_ns < 150000;

    // 2. Same-core higher-priority wake: waker still inside 0x1B (!moved path) is released and waited out
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 30; t.core = 0; t.mask = 1; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0; atomic_store(&request_busy, 0); atomic_store(&g_samecore_seen, 0);
    assert(!pthread_create(&w, NULL, samecore_save_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r);
    r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r);
    usleep(80);
    atomic_store(&request_busy, 1);
    pthread_join(w, NULL);
    int samecore_ok = atomic_load(&g_samecore_seen) == 1 && atomic_load(&request_busy) == 0;
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);

    // 3. Blocking SleepThread clears wake_by even after dm_thread_service_request cleared nhand
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0; atomic_store(&g_sleep_cleared, 0);
    assert(!pthread_create(&w, NULL, sleep_clear_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r);
    r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r);
    pthread_join(w, NULL);
    int sleep_ok = atomic_load(&g_sleep_cleared);
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);

    // 4. Thread exit and HLE event wakes never set wake_by (joiner does not stall on exiting thread)
    thr_t *cur_thr = pthread_getspecific(g_keythr);
    atomic_store(&cur_thr->wake_by, NULL);
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 44; t.core = 0; t.mask = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    worker_ready = 0;
    assert(!pthread_create(&w, NULL, exit_target_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    r[0] = t.handle; svc_thread(0x09, r);
    r[0] = 0; r[1] = (uint64_t)&t.handle; r[2] = 1; r[3] = (uint64_t)-1ll;
    svc_thread(0x18, r);
    pthread_join(w, NULL);
    int no_exit_wake = atomic_load(&cur_thr->wake_by) == NULL;
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);

    // 5. HLE event signal never sets wake_by on a woken waiter
    uint32_t ew = 0; g_hle_er = hle_new_event(&ew);
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    worker_ready = 0; atomic_store(&g_hle_wake_seen, 0);
    assert(!pthread_create(&w, NULL, hle_wait_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 4; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    hle_signal_event_handle(ew);
    pthread_join(w, NULL);
    int no_hle_wake = !atomic_load(&g_hle_wake_seen);
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);
    r[0] = ew; svc_thread(0x16, r); r[0] = g_hle_er; svc_thread(0x16, r);

    // 6. Waker stalled 15 ms inside thr_svc_enter..thr_svc_leave (past 5 ms SERVICE_START_WAIT_NS): worker waits it out via svc_gen
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0; atomic_store(&request_busy, 0); atomic_store(&g_svcleave_seen, 0);
    assert(!pthread_create(&w, NULL, svcleave_stall_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    thr_svc_enter(r, 0); r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r); thr_svc_leave();
    thr_svc_enter(r, 0); r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r);
    usleep(15000);   // simulate 15 ms OS preemption before thr_svc_leave completes
    thr_svc_leave();
    atomic_store(&request_busy, 1);
    pthread_join(w, NULL);
    int svcleave_ok = atomic_load(&g_svcleave_seen) == 1 && atomic_load(&request_busy) == 0;
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);

    // 7. Waker leaves 0x1B and immediately re-enters another SVC (svc_state & 1 set again): worker does not falsely stall
    memset(&t, 0, sizeof t); pthread_cond_init(&t.cv, NULL); pthread_cond_init(&t.pcv, NULL);
    t.prio = 46; t.core = 1; t.mask = 2; t.started = 1; t.entered = 1;
    pthread_mutex_lock(&G); t.handle = h_new(O_THREAD, &t); t.all = g_all; g_all = &t; pthread_mutex_unlock(&G);
    wake_lk = 0; wake_cv = 0; worker_ready = 0; g_reenter_ns = 0;
    assert(!pthread_create(&w, NULL, reenter_svc_work, &t));
    for (;;) { pthread_mutex_lock(&G); int ready = worker_ready && t.wkind == 2; pthread_mutex_unlock(&G); if (ready) break; usleep(100); }
    st32((uint64_t)&wake_lk, main_handle);
    thr_svc_enter(r, 0); r[0] = (uint64_t)&wake_cv; r[1] = 1; svc_thread(0x1D, r); thr_svc_leave();
    thr_svc_enter(r, 0); r[0] = (uint64_t)&wake_lk; svc_thread(0x1B, r); thr_svc_leave();
    thr_svc_enter(r, 0);   // simulate immediately entering a blocking SVC while worker runs
    pthread_join(w, NULL);
    thr_svc_leave();
    int reenter_ok = g_reenter_ns < 5000000;
    pthread_mutex_lock(&G); g_all = t.all;
    slot = t.handle - 0x1000; g_h[slot].type = O_FREE; g_h[slot].obj = NULL;
    pthread_mutex_unlock(&G);
    pthread_cond_destroy(&t.cv); pthread_cond_destroy(&t.pcv);

    int ok = fast_stale && samecore_ok && sleep_ok && no_exit_wake && no_hle_wake && svcleave_ok && reenter_ok;
    printf("%s: narrowed save request (svc %llu us, stale %llu us, samecore %d, sleep_clear %d, svcleave %d, reenter %llu us, exit_wake %d, hle_wake %d)\n",
           ok ? "PASS" : "FAIL", (unsigned long long)(g_svc_ns / 1000), (unsigned long long)(g_stale_ns / 1000), samecore_ok, sleep_ok, svcleave_ok, (unsigned long long)(g_reenter_ns / 1000), !no_exit_wake, !no_hle_wake);
    return ok;
}
// PEANUTS end
int main(int argc, char **argv) {
    (void)argv;
    alarm(10);
    setenv("DM_CORE_PREEMPT", argc > 1 ? "1" : "0", 1);
    setenv("DM_SPIN", "backoff=0", 1);   // plain yields only: a back-off sleep would end the yielding thread's handoff on its own
    main_handle = svc_thread_main_init();
    condition_order();
    int ok = 1;
    ok &= native_wait_handoff();
    ok &= native_join_handoff();
    ok &= service_request_start(0);
    for (int i = 0; i < 20; i++) ok &= service_request_start(1 + i % 2);
    for (int i = 0; i < 20; i++) ok &= service_request_wake();   // PEANUTS
    ok &= save_request_narrowed_cases();   // PEANUTS
    if (argc == 1) for (int kind = 0; kind <= 3; kind++) ok &= handoff_scope(kind);   // with every runnable peer checked (core_preempt), the busy peer holds the signaller by design
    for (int kind = 0; kind <= 4; kind++) if (kind != 3) {
        ok &= delayed_wake(1000, kind, 0);
        ok &= delayed_wake(20000, kind, 0);
    }
    for (int exclusion = 1; exclusion <= 7; exclusion++) {
        ok &= delayed_wake(20000, 0, exclusion);
        ok &= delayed_wake(20000, 4, exclusion);
    }
    return ok ? 0 : 1;
}
