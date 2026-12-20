// PEANUTS(upstream-candidate): SetThreadActivity (SVC 0x32) and GetThreadContext3 (SVC 0x33) against a guest thread blocked in a native HLE wait
// (h_oe_PopMsg / dm_thread_native_wait / dm_host_lock). Reproduces the startup stall where IL2CPP's GC suspends a worker waiting on an empty
// system-notification queue: without the fix, SetThreadActivity loops forever waiting for SIGUSR2 to catch the thread in guest code.
// Only a wait entered on the host big stack counts as paused (its guest registers were saved at the guest call, dm_bigstack_guest_ctx); the
// test stands in for dm_bigstack_guest_ctx with a per-thread fake (the real one is checked on arm64 by t_bigstack.c).
// Checked with real pthreads:
//   1. Pausing a big-stack thread already blocked in h_oe_PopMsg returns promptly, GetThreadContext3 returns exactly the saved guest sp/fp/lr/x18/x19..x28,
//      and no notification is invented.
//   2. A notification arriving while the thread is paused does not deadlock dm_focus_set (g_mq_lock is not held during the pause wait), does not consume the
//      notification, and does not let the thread return to guest code until SetThreadActivity(0) resumes it; after resume the real notification is returned.
//   3. A pause requested while the thread is in host code just before entering h_oe_PopMsg completes as soon as it enters the native wait.
//   4. Pausing a thread blocked in dm_host_lock does not deadlock the mutex when the holder unlocks it before resuming the paused waiter.
//   5. dm_guest_stop_all / dm_guest_resume_all leaves a thread paused by SetThreadActivity in h_oe_PopMsg paused until SetThreadActivity(0).
//   6. A wait not on the big stack is not reported paused by the native-wait path: the pause completes only once the thread is back in guest code,
//      stopped there by the pause signal (context from the signal, pc in guest code).
#define _GNU_SOURCE
#include "../dm.h"
#include "../hle.h"
#include <assert.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

#undef HLE_FORCE_BIG
#define HLE_FORCE_BIG HLE_FORCE   // x86_64 PC test calls h_oe_PopMsg directly; real arm64 bigstack context is tested in t_bigstack

#if defined(__x86_64__)
static __uint128_t g_no_v[32];
#undef PLAT_UC_X
#undef PLAT_UC_FP
#undef PLAT_UC_LR
#undef PLAT_UC_SP
#undef PLAT_UC_PC
#undef PLAT_UC_CPSR
#undef PLAT_UC_V
#undef PLAT_UC_FPSR
#undef PLAT_UC_FPCR
#define PLAT_UC_X(uc, i) ((uint64_t)((uc) != NULL) * 0 + (uint64_t)(i) * 0)
#define PLAT_UC_FP(uc) 0
#define PLAT_UC_LR(uc) 0
#define PLAT_UC_SP(uc) ((uint64_t)(uc)->uc_mcontext.gregs[REG_RSP])
#define PLAT_UC_PC(uc) ((uint64_t)(uc)->uc_mcontext.gregs[REG_RIP])
#define PLAT_UC_CPSR(uc) 0
#define PLAT_UC_V(uc) g_no_v
#define PLAT_UC_FPSR(uc) 0
#define PLAT_UC_FPCR(uc) 0
#else
static struct fpsimd_context g_no_fpsimd;
struct fpsimd_context *plat_uc_fpsimd(ucontext_t *uc) { (void)uc; return &g_no_fpsimd; }
#endif

static __thread void *t_slot18;
#undef dm_slot_get
#define dm_slot_get(s) ((s) == 18 ? t_slot18 : (void *)0)

#include "../hle_thread.c"
#include "../hle_oe.c"

// Fake big stack: a worker that sets t_fake_bs "waits on the big stack" with the guest sp, fp, lr and x19..x28 in t_fake_ctx
static __thread int t_fake_bs;
static __thread uint64_t t_fake_ctx[13];
int dm_bigstack_guest_ctx(uintptr_t cur_sp, uint64_t *sp_out, uint64_t *fp_out, uint64_t *lr_out, uint64_t x19_28[10]) {
    (void)cur_sp;
    if (!t_fake_bs) return 0;
    *sp_out = t_fake_ctx[0]; *fp_out = t_fake_ctx[1]; *lr_out = t_fake_ctx[2];
    memcpy(x19_28, t_fake_ctx + 3, 10 * sizeof *x19_28);
    return 1;
}
static void fake_ctx_fill(uint64_t *c, uint64_t seed) { for (int i = 0; i < 13; i++) c[i] = seed + (uint64_t)i * 0x10; }

// ---- Host stubs ----
struct dm_flags g_flag;
uint64_t g_t0_ns;
void crash_thread_init(void) {}
void guest_thread_init(void) {}
void guest_thread_set_id(uint64_t id) { (void)id; }
void guest_gate_stack(int own_stack) { (void)own_stack; }
void *guest_sym(const char *name) { (void)name; return NULL; }
uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
uint64_t guest_ns(void) { return now_ns(); }
int dm_detclock_enabled(void) { return 0; }
__thread _Atomic int dm_host_work;
pthread_key_t g_key18;
void dm_audio_suspend(int on) { (void)on; }
void guest_clock_freeze_for(int reason, int on) { (void)reason; (void)on; }
void dm_gfx_suspend(int on) { (void)on; }
int plat_mem_read(uint64_t addr, void *out, size_t len) { (void)addr; (void)out; (void)len; return -1; }
plat_thread_t plat_thread_of(pthread_t t) { (void)t; return 0; }
plat_thread_t plat_thread_self(void) { return 0; }
void plat_thread_set_name(const char *name) { (void)name; }
int plat_thread_suspend(plat_thread_t t) { (void)t; return -1; }
int plat_thread_get_regs(plat_thread_t t, plat_regs_t *r) { (void)t; (void)r; return -1; }
void plat_thread_resume(plat_thread_t t) { (void)t; }
int plat_thread_run_state(plat_thread_t t) { (void)t; return -1; }
int64_t plat_thread_cpu_us(plat_thread_t t) { (void)t; return 0; }
int plat_threads(plat_thread_t **list, unsigned *n) { (void)list; (void)n; return -1; }
void plat_threads_release(plat_thread_t *list, unsigned n) { (void)list; (void)n; }
int plat_qos_set_self(plat_qos_t q) { (void)q; return 0; }
plat_qos_t plat_qos_of(pthread_t t) { (void)t; return PLAT_QOS_USER_INITIATED; }
void *plat_qos_override_start(pthread_t t, plat_qos_t q) { (void)t; (void)q; return NULL; }
void plat_qos_override_end(void *o) { (void)o; }
size_t plat_page_size(void) { return 4096; }

#define GUEST __attribute__((section("guestcode"), noinline))
extern const char __start_guestcode[], __stop_guestcode[];
static module_t g_fake_module;
module_t *module_of(const void *p) { return (const char *)p >= __start_guestcode && (const char *)p < __stop_guestcode ? &g_fake_module : NULL; }

void dm_thread_enter(uint64_t entry, uint64_t arg, uint64_t sp) {
    (void)sp;
    ((void (*)(uint64_t))entry)(arg);
    uint64_t r[32] = {0};
    svc_thread(0x0A, r);
    abort();
}

static uint32_t start_thr(void (*fn)(uint64_t), void *arg) {
    uint64_t r[32] = {0, (uint64_t)(uintptr_t)fn, (uint64_t)(uintptr_t)arg, 0, 44, 0};
    assert(svc_thread(0x08, r) && r[0] == 0);
    uint32_t h = (uint32_t)r[1];
    r[0] = h;
    assert(svc_thread(0x09, r) && r[0] == 0);
    return h;
}

static int g_fail;
static void check(int ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fail += !ok;
    fflush(stdout);
}
static void on_alarm(int sig) {
    (void)sig;
    static const char m[] = "FAIL watchdog timeout (SetThreadActivity stalled on native wait)\n";
    if (write(1, m, sizeof m - 1)) {}
    _exit(99);
}

static void oe_reset(void) {
    pthread_mutex_lock(&g_mq_lock);
    g_mqh = g_mqn = 0;
    pthread_mutex_unlock(&g_mq_lock);
    g_focus = 1; g_seen = 1; g_applets = 0; g_opmode = 1;
    g_ntf_opmode = g_ntf_perfmode = g_ntf_gfxscale = 0;
    g_gfx_scale = 3; g_focus_mode = -1;
}

// Worker 1 & 2: blocks in h_oe_PopMsg, records returned message and guest-side progress
typedef struct {
    _Atomic int entered;
    _Atomic int popped;
    _Atomic uint32_t msg;
    _Atomic int guest_ran;
    _Atomic uint64_t stack_probe;
    _Atomic int delay_enter;
    uint64_t slot18_val;
    int bs;                    // wait on the (fake) big stack with guest context ctx
    uint64_t ctx[13];
    _Atomic int spin;          // after popping, stay in guest code until spin is cleared
} pop_work_t;

GUEST static void mark_guest_ran(pop_work_t *w) {
    atomic_store(&w->guest_ran, 1);
}
GUEST static void guest_spin(pop_work_t *w) {
    while (atomic_load(&w->spin)) {}
}

static void t_pop_worker(uint64_t arg) {
    pop_work_t *w = (pop_work_t *)arg;
    t_slot18 = (void *)(uintptr_t)w->slot18_val;
    t_fake_bs = w->bs; memcpy(t_fake_ctx, w->ctx, sizeof t_fake_ctx);
    atomic_store(&w->stack_probe, (uint64_t)(uintptr_t)__builtin_frame_address(0));
    atomic_store(&w->entered, 1);
    while (atomic_load(&w->delay_enter)) usleep(200);
    uint32_t m = h_oe_PopMsg();
    atomic_store(&w->msg, m);
    atomic_store(&w->popped, 1);
    t_fake_bs = 0;
    mark_guest_ran(w);
    guest_spin(w);
}

static int wait_native_wait_active(uint32_t handle, int timeout_ms) {
    uint64_t end = now_ns() + (uint64_t)timeout_ms * 1000000ull;
    while (now_ns() < end) {
        pthread_mutex_lock(&G);
        thr_t *t = h_peek(handle, O_THREAD);
        int active = t && t->native_wait > 0;
        pthread_mutex_unlock(&G);
        if (active) return 1;
        usleep(500);
    }
    return 0;
}

// Worker 3: host-lock contention worker
typedef struct {
    pthread_mutex_t mu;
    _Atomic int acquired;
    _Atomic int done;
} lock_work_t;

static void t_lock_worker(uint64_t arg) {
    lock_work_t *lw = (lock_work_t *)arg;
    t_fake_bs = 1; fake_ctx_fill(t_fake_ctx, 0x7000);
    dm_host_lock(&lw->mu);
    t_fake_bs = 0;
    atomic_store(&lw->acquired, 1);
    pthread_mutex_unlock(&lw->mu);
    atomic_store(&lw->done, 1);
}

static void *release_delay_later(void *arg) {
    pop_work_t *w = (pop_work_t *)arg;
    usleep(15000);
    atomic_store(&w->delay_enter, 0);
    return NULL;
}
static void *notify_later(void *arg) {
    (void)arg;
    usleep(60000);
    dm_focus_set(2);
    return NULL;
}

int main(void) {
    signal(SIGALRM, on_alarm);
    alarm(10);
    unsetenv("DM_OE_SCRIPT");
    setenv("DM_CORE_PREEMPT", "0", 1);
    svc_thread_main_init();
    oe_reset();

    // ---- Test 1 & 2: Pause while already blocked in h_oe_PopMsg, inspect context, send notification while paused, then resume ----
    pop_work_t w1 = {0};
    w1.slot18_val = 0x0000deadbeef1818ull;
    w1.bs = 1; fake_ctx_fill(w1.ctx, 0x100000);
    uint32_t h1 = start_thr(t_pop_worker, &w1);
    assert(wait_native_wait_active(h1, 2000));

    uint64_t t0 = now_ns();
    uint64_t q[32] = {h1, 1};
    assert(svc_thread(0x32, q));
    uint64_t pause_ms = (now_ns() - t0) / 1000000ull;
    check(q[0] == 0 && pause_ms < 500, "1a: SetThreadActivity(pause) on thread blocked in h_oe_PopMsg returns promptly");

    hz_ctx_t ctx;
    memset(&ctx, 0xaa, sizeof ctx);
    q[0] = (uint64_t)(uintptr_t)&ctx; q[1] = h1;
    assert(svc_thread(0x33, q));
    int regs_eq = 1;
    for (int i = 0; i < 10; i++) regs_eq &= ctx.r[19 + i] == w1.ctx[3 + i];
    check(q[0] == 0 && ctx.sp == w1.ctx[0] && ctx.fp == w1.ctx[1] && ctx.lr == w1.ctx[2] && ctx.pc == w1.ctx[2] && ctx.r[18] == w1.slot18_val && regs_eq,
          "1b: GetThreadContext3 returns the saved big-stack guest sp/fp/lr, x18 and x19..x28 for the native-wait thread");

    uint32_t probe_msg = 0xdeadbeefu;
    check(!h_oe_TryPopMsg(&probe_msg) && probe_msg == 0xdeadbeefu && !atomic_load(&w1.popped),
          "1c: pausing invents no notification and worker has not popped");

    // Test 2: Queue notification while worker is paused; worker must wake from condvar, release g_mq_lock, and wait for resume
    dm_focus_set(2);
    usleep(30000);
    // If worker held g_mq_lock across the pause wait, this second dm_focus_set would deadlock
    dm_focus_set(1);
    check(!atomic_load(&w1.popped) && !atomic_load(&w1.guest_ran),
          "2a: notification while paused does not deadlock g_mq_lock or let worker return to guest code");

    // GetThreadContext3 must still succeed while worker is parked at native-wait exit
    memset(&ctx, 0, sizeof ctx);
    q[0] = (uint64_t)(uintptr_t)&ctx; q[1] = h1;
    assert(svc_thread(0x33, q));
    check(q[0] == 0 && ctx.sp == w1.ctx[0] && ctx.lr == w1.ctx[2] && ctx.r[19] == w1.ctx[3],
          "2b: GetThreadContext3 still returns the saved context while paused at native-wait exit");

    // Resume worker: it must now finish h_oe_PopMsg and receive focus notification 15
    q[0] = h1; q[1] = 0;
    assert(svc_thread(0x32, q));
    check(q[0] == 0, "2c: SetThreadActivity(resume) succeeds");
    uint64_t wait_end = now_ns() + 2000000000ull;
    while (!atomic_load(&w1.guest_ran) && now_ns() < wait_end) usleep(500);
    check(atomic_load(&w1.popped) && atomic_load(&w1.msg) == 15 && atomic_load(&w1.guest_ran),
          "2d: after resume worker pops real notification 15 and runs guest code");

    // ---- Test 3: Pause requested while worker is still in host code before entering h_oe_PopMsg ----
    oe_reset();
    pop_work_t w2 = {0};
    w2.slot18_val = 0x0000cafe00001818ull;
    w2.bs = 1; fake_ctx_fill(w2.ctx, 0x200000);
    atomic_store(&w2.delay_enter, 1);
    uint32_t h2 = start_thr(t_pop_worker, &w2);
    while (!atomic_load(&w2.entered)) usleep(200);
    pthread_t rel_th;
    assert(pthread_create(&rel_th, NULL, release_delay_later, &w2) == 0);
    t0 = now_ns();
    q[0] = h2; q[1] = 1;
    assert(svc_thread(0x32, q));
    pause_ms = (now_ns() - t0) / 1000000ull;
    pthread_join(rel_th, NULL);
    check(q[0] == 0 && pause_ms < 500, "3a: SetThreadActivity(pause) completes as soon as host thread enters native wait");

    // Test 5: dm_guest_stop_all / dm_guest_resume_all leaves game-paused native-wait thread paused
    int sr = dm_guest_stop_all(200000000ull);
    if (sr == 0) dm_guest_resume_all();
    dm_focus_set(3);
    usleep(25000);
    check(sr == 0 && !atomic_load(&w2.popped) && !atomic_load(&w2.guest_ran),
          "5a: dm_guest_stop_all/resume_all preserves SetThreadActivity pause on native-wait thread");

    q[0] = h2; q[1] = 0;
    assert(svc_thread(0x32, q));
    wait_end = now_ns() + 2000000000ull;
    while (!atomic_load(&w2.guest_ran) && now_ns() < wait_end) usleep(500);
    check(atomic_load(&w2.popped) && atomic_load(&w2.msg) == 15 && atomic_load(&w2.guest_ran),
          "5b: worker completes h_oe_PopMsg with 15 once SetThreadActivity(0) resumes it");

    // ---- Test 4: Pause during dm_host_lock contention does not hold mutex while paused ----
    lock_work_t lw = { .mu = PTHREAD_MUTEX_INITIALIZER };
    pthread_mutex_lock(&lw.mu);
    uint32_t h3 = start_thr(t_lock_worker, &lw);
    assert(wait_native_wait_active(h3, 2000));
    q[0] = h3; q[1] = 1;
    assert(svc_thread(0x32, q));
    check(q[0] == 0, "4a: SetThreadActivity(pause) succeeds on thread blocked in dm_host_lock");
    pthread_mutex_unlock(&lw.mu);
    usleep(25000);
    int can_reacquire = (pthread_mutex_trylock(&lw.mu) == 0);
    if (can_reacquire) pthread_mutex_unlock(&lw.mu);
    check(can_reacquire && !atomic_load(&lw.acquired),
          "4b: paused dm_host_lock waiter does not hold host mutex while paused");
    q[0] = h3; q[1] = 0;
    assert(svc_thread(0x32, q));
    wait_end = now_ns() + 2000000000ull;
    while (!atomic_load(&lw.done) && now_ns() < wait_end) usleep(500);
    check(atomic_load(&lw.acquired) && atomic_load(&lw.done),
          "4c: after resume dm_host_lock waiter acquires mutex and finishes");

    // ---- Test 6: a native wait not on the big stack is not reported paused; the pause signal stops the thread back in guest code ----
    oe_reset();
    pop_work_t w6 = {0};
    w6.slot18_val = 0x0000600000001818ull;
    atomic_store(&w6.spin, 1);
    uint32_t h6 = start_thr(t_pop_worker, &w6);
    assert(wait_native_wait_active(h6, 2000));
    pthread_mutex_lock(&G);
    thr_t *t6 = h_peek(h6, O_THREAD);
    int not_exact = t6 && t6->native_wait > 0 && !t6->nat_ctx_ok;
    pthread_mutex_unlock(&G);
    check(not_exact, "6a: a native wait off the big stack has no saved context (nat_ctx_ok 0)");
    pthread_t nt;
    assert(pthread_create(&nt, NULL, notify_later, NULL) == 0);
    t0 = now_ns();
    q[0] = h6; q[1] = 1;
    assert(svc_thread(0x32, q));
    pause_ms = (now_ns() - t0) / 1000000ull;
    pthread_join(nt, NULL);
    int popped_first = atomic_load(&w6.popped);
    memset(&ctx, 0, sizeof ctx);
    q[0] = (uint64_t)(uintptr_t)&ctx; q[1] = h6;
    assert(svc_thread(0x33, q));
    int pc_guest = ctx.pc >= (uint64_t)(uintptr_t)__start_guestcode && ctx.pc < (uint64_t)(uintptr_t)__stop_guestcode;
    check(pause_ms >= 40 && popped_first && atomic_load(&w6.msg) == 15,
          "6b: SetThreadActivity(pause) does not count the off-big-stack native wait as paused (completes after the thread leaves it)");
    check(q[0] == 0 && pc_guest && ctx.r[18] == w6.slot18_val, "6c: the context comes from the pause signal in guest code");
    q[0] = h6; q[1] = 0;
    assert(svc_thread(0x32, q));
    atomic_store(&w6.spin, 0);

    printf(g_fail ? "FAILED: %d\n" : "all passed%.0d\n", g_fail);
    fflush(stdout);
    _exit(g_fail ? 1 : 0);
}
