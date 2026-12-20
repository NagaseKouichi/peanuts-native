// A renderer's updates are held for a rendered frame only when it was opened with effects (hle_audren.c ar_holds): the frame between two updates is there for an effect's
// initialization. A renderer opened without effects passes every update straight to the SDK, with no wait and no catch-up frame; one with effects is held as before; DM_AUDREN_WAIT
// set (1, 0 or empty) holds every renderer as before, and still chooses how a held update gets its frame. The effect count is read only from a parameter in a layout the host knows
// (the revision at +0x34, or SDK 8's at +0x38); any other is held. Nothing renders here (there is no render thread), so a held update that finds no frame since the one before
// renders a catch-up frame (after waiting 15 ms for the render thread's frame when none is queued, unless DM_AUDREN_WAIT is 0 or empty): the catch-up count tells a held renderer
// from one that is not. Each case runs in a process of its own, since the switch is read once.
#include "../hle.h"
#include <assert.h>
#include <sys/wait.h>
#include "../hle_audren.c"
int dm_audren_served(void) { return 0; }   // the host's audio renderer service (hle_audren_svc.c), not served here

// The SDK, as far as an open, an update and a catch-up render reach it. The renderers' objects and systems are slots of these arrays
static uint8_t objs[AR_MAX], systems[AR_MAX];
static int sdk_updates[AR_MAX], next_obj;
static Result sdk_open(void **handle, const uint8_t *param, void *work, size_t size) {
    (void)work; (void)size;
    assert(*(int32_t *)(param + P_DEVICE) == 1 && *(int32_t *)(param + P_MODE) == 1);
    handle[0] = &objs[next_obj++ % AR_MAX]; handle[1] = NULL;
    return RES_OK;
}
static Result sdk_open_ev(void **handle, void *ev, const uint8_t *param, void *work, size_t size) { (void)ev; return sdk_open(handle, param, work, size); }
static void sdk_close(void *obj, void *state) { (void)obj; (void)state; }
static Result sdk_update(void *sys, void *o, size_t on, void *p, size_t pn, const void *in, size_t inn) {
    (void)o; (void)on; (void)p; (void)pn; (void)in; (void)inn;
    sdk_updates[(uint8_t *)sys - systems]++;
    return RES_OK;
}
static int sdk_one(void *sys) { (void)sys; return 1; }   // execution mode and rendering device: manual, CPU
static uint8_t commands[0x100];
static uint8_t *sdk_cbuf(void *sys) { (void)sys; return commands; }
static size_t sdk_cbsz(void *sys) { (void)sys; return sizeof commands; }
static size_t sdk_generate(void *sys, void *cl, size_t n) { (void)sys; (void)cl; (void)n; return 0; }   // an empty command list: capture finds nothing to play
static void sdk_nothing(void *p) { (void)p; }
static void sdk_tmax(void *proc, uint32_t t) { (void)proc; (void)t; }
static void sdk_setup(void *proc, const void *cl, size_t n) { (void)proc; (void)cl; (void)n; }
static void sdk_attach(void *ev, uint32_t h, int managed, int clear) { (void)ev; (void)h; (void)managed; (void)clear; }
static uint32_t sdk_readable(const void *ev) { (void)ev; return 1; }
// render_once's update_lock reads the update's first instructions for its lock: it gets nops (no lock found, so SdkMutexType's functions), not this file's code, which is not arm64
// on every host. The update hook has taken sdk_update by then: a renderer's first update renders no catch-up frame
static uint32_t nops[24];
static int update_taken;
void *guest_sym(const char *name) {
    if (!strcmp(name, hle_force_h_ar_Open0.name)) return sdk_open;
    if (!strcmp(name, hle_force_h_ar_Open.name)) return sdk_open_ev;
    if (!strcmp(name, hle_force_h_ar_Close.name)) return sdk_close;
    if (!strcmp(name, hle_force_h_ars_Update.name)) return update_taken++ ? (void *)nops : (void *)sdk_update;
    if (!strcmp(name, "_ZNK2nn5audio6server17AudioRenderSystem16GetExecutionModeEv") || !strcmp(name, "_ZNK2nn5audio6server17AudioRenderSystem18GetRenderingDeviceEv")) return sdk_one;
    if (!strcmp(name, "_ZNK2nn5audio6server17AudioRenderSystem26GetCommandBufferWorkBufferEv")) return sdk_cbuf;
    if (!strcmp(name, "_ZNK2nn5audio6server17AudioRenderSystem30GetCommandBufferWorkBufferSizeEv")) return sdk_cbsz;
    if (!strcmp(name, "_ZN2nn5audio6server17AudioRenderSystem15GenerateCommandEPvm")) return sdk_generate;
    if (!strcmp(name, "_ZN2nn2os12SdkMutexType4LockEv") || !strcmp(name, "_ZN2nn2os12SdkMutexType6UnlockEv")) return sdk_nothing;
    if (!strcmp(name, "_ZN2nn5audio3dsp20CommandListProcessor17SetProcessTimeMaxEj")) return sdk_tmax;
    if (!strcmp(name, "_ZN2nn5audio3dsp20CommandListProcessor5SetupEPKvm")) return sdk_setup;
    if (!strcmp(name, "_ZN2nn5audio3dsp20CommandListProcessor7ProcessEv")) return sdk_nothing;
    if (!strcmp(name, "_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE")) return sdk_nothing;   // the renderer's own event (ar_open, h_ar_Close)
    if (!strcmp(name, "_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE")) return sdk_attach;
    if (!strcmp(name, "_ZN2nn2os30GetReadableHandleOfSystemEventEPKNS0_15SystemEventTypeE")) return sdk_readable;
    return NULL;
}
void *objmap_get(const void *key) { (void)key; return NULL; }
void objmap_put(const void *key, void *value) { (void)key; (void)value; }
void *objmap_del(const void *key) { (void)key; return NULL; }
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t stack) { (void)fn; (void)arg; (void)prio; (void)stack; return NULL; }   // no render thread
void dm_guest_thread_join(void *tt) { (void)tt; }
// CLOCK_REALTIME: the clock the hook's waits use, so a wait measured here is never shorter than the wait
uint64_t now_ns(void) { struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec; }
module_t *module_of(const void *p) { (void)p; return NULL; }
__thread _Atomic int dm_host_work;
void *dm_pcmout_open(int ch) { (void)ch; return NULL; }
void dm_pcmout_close(void *k) { (void)k; }
void dm_pcmout_start(void *k) { (void)k; }
int dm_pcmout_append(void *k, void *b) { (void)k; (void)b; return 0; }
void *dm_pcmout_released(void *k) { (void)k; return NULL; }
void dm_pcmout_wait(void *k, int ms) { (void)k; (void)ms; }
void hle_bind_system_event(void *ev, int ac) { (void)ev; (void)ac; }
uint32_t hle_dup_readable_handle(uint32_t h) { return h; }
static uint8_t *cleared; static int clears, event_set;   // the event last cleared, the clears, and the renderer event as the game sees it (set by a frame's signal until cleared)
void hle_clear_system_event(void *ev) { cleared = ev; clears++; event_set = 0; }

// An AudioRendererParameter: the counts, then a CPU renderer with manual execution (the game's own, so the open keeps the SDK's contract), and the revision where `layout` puts it:
// 9 at +0x34 (SDK 9 and later; the bytes after its 0x38 are not the game's), 8 at +0x38 behind SDK 8's extra word, 0 nowhere
static void param(uint8_t *p, int32_t effects, int layout) {
    const int32_t words[] = {48000, 240, 24, 2, 96, 1, effects, 0, 0, 0, 0, 1, 1};
    memset(p, 0xa5, P_SIZE); memcpy(p, words, sizeof words);
    if (layout == 9) *(uint32_t *)(p + 0x34) = 0x39564552;
    if (layout == 8) { *(uint32_t *)(p + 0x34) = 0; *(uint32_t *)(p + 0x38) = 0x38564552; }
}
static uint8_t *sys_of(const ar_t *a) { return &systems[(uint8_t *)a->handle[0] - objs]; }
static ar_t *open_unnamed(int32_t effects, int layout) {   // its system not known yet, as before its render thread's first render
    uint8_t p[P_SIZE]; param(p, effects, layout);
    void *handle[2]; static uint8_t work[0x1000];
    assert(!h_ar_Open0(handle, p, work, sizeof work));
    ar_t *a = NULL;
    for (int i = 0; i < AR_MAX && !a; i++) if (g_ar[i].handle[0] == handle[0]) a = &g_ar[i];
    assert(a && atomic_load(&a->open) && !a->sys);
    return a;
}
static ar_t *open_renderer(int32_t effects, int layout) {
    ar_t *a = open_unnamed(effects, layout);
    a->sys = sys_of(a);   // as the render thread names it at its first render
    return a;
}
static void close_renderer(ar_t *a) { h_ar_Close(a->handle[0], a->handle[1]); assert(!a->handle[0]); }
static int sys_updates(const ar_t *a) { return sdk_updates[a->sys - systems]; }
static void update(ar_t *a) { uint8_t out[16], perf[16], in[16] = {0}; assert(h_ars_Update(a->sys, out, sizeof out, perf, sizeof perf, in, sizeof in) == RES_OK); }

// Five updates in a row: every one reaches the SDK, and a held renderer renders a catch-up frame before each but the first (four fill the catch-up queue, CQ, so none waits for room)
static void check(ar_t *a, int held) {
    int u = sys_updates(a); uint64_t c = atomic_load(&a->catchups), r = atomic_load(&a->renders);
    for (int i = 0; i < 5; i++) update(a);
    assert(sys_updates(a) == u + 5);
    assert(atomic_load(&a->catchups) == c + (held ? 4 : 0) && atomic_load(&a->renders) == r + (held ? 4 : 0));
}

// The field and the layouts: a count from a parameter with its revision at +0x34 or (SDK 8) at +0x38; -1 for no revision, a revision word below REV1, a count out of range
static void test_effects_field(void) {
    uint8_t p[P_SIZE];
    param(p, 0, 9); assert(ar_effects(p) == 0);
    param(p, 3, 9); assert(ar_effects(p) == 3);
    param(p, 0, 8); assert(ar_effects(p) == 0);
    param(p, 16, 8); assert(ar_effects(p) == 16);
    param(p, 0, 0); assert(ar_effects(p) == -1);
    param(p, 0, 9); *(uint32_t *)(p + 0x34) = 0x30564552; assert(ar_effects(p) == -1);
    param(p, -1, 9); assert(ar_effects(p) == -1);
    param(p, 0x100001, 8); assert(ar_effects(p) == -1);
}

// switch unset: a game with two renderers, one opened without effects and one with (SDK 8's layout), updated in turns: only the second is held, and its updates wait for a frame
// first; a parameter of no known layout is held
static void case_default(void) {
    ar_t *plain = open_renderer(0, 9), *fx = open_renderer(4, 8);
    assert(!ar_holds(plain) && ar_holds(fx));
    uint64_t t0 = now_ns();
    for (int i = 0; i < 5; i++) { update(plain); update(fx); }
    assert(now_ns() - t0 >= 15000000u);   // fx's first held update waited 15 ms for the render thread's frame (the later ones find a catch-up frame queued and render the next at once)
    assert(sys_updates(plain) == 5 && atomic_load(&plain->catchups) == 0 && atomic_load(&plain->renders) == 0);
    assert(sys_updates(fx) == 5 && atomic_load(&fx->catchups) == 4);
    for (int i = 0; i < 20; i++) update(plain);   // many updates in a row: none is held
    assert(sys_updates(plain) == 25 && atomic_load(&plain->catchups) == 0);
    close_renderer(fx);
    ar_t *unknown = open_renderer(0, 0);
    assert(unknown->effects == -1 && ar_holds(unknown));
    check(unknown, 1);
    close_renderer(unknown); close_renderer(plain);
}
static void case_wait_on(void) {   // DM_AUDREN_WAIT=1: every renderer held as before, waiting for the render thread's frame first
    ar_t *plain = open_renderer(0, 9), *fx = open_renderer(2, 8);
    assert(ar_holds(plain) && ar_holds(fx));
    uint64_t t0 = now_ns();
    check(plain, 1);
    assert(now_ns() - t0 >= 15000000u);
    check(fx, 1);
    close_renderer(plain); close_renderer(fx);
}
static void case_wait_off(void) {   // DM_AUDREN_WAIT=0: every renderer held as before, its catch-up frames rendered at once; one of no known layout too
    ar_t *plain = open_renderer(0, 8), *unknown = open_renderer(0, 0);
    check(plain, 1); check(unknown, 1);
    close_renderer(plain); close_renderer(unknown);
}
static void case_wait_empty(void) {   // DM_AUDREN_WAIT set to nothing: set all the same (its wait reads it as 0)
    ar_t *plain = open_renderer(0, 9);
    check(plain, 1);
    close_renderer(plain);
}

// Two renderers opened and neither named yet: their render threads name them a little later, here a thread that renders each once through ar_exec as a render thread's first
// render does. An update of either system used to go to the SDK unheld until then, so a renderer with effects that took two updates before its first render lost an effect's
// initialization
static ar_t *namer_ar[2]; static int namer_ms;
static void *namer(void *arg) {
    (void)arg;
    usleep((useconds_t)namer_ms * 1000);
    for (int i = 0; i < 2; i++) { t_ar = namer_ar[i]; assert(ar_exec(sys_of(namer_ar[i])) == RES_OK); }
    return NULL;
}
static uint8_t *sys_known(ar_t *a) { pthread_mutex_lock(&g_ar_mu); uint8_t *s = a->sys; pthread_mutex_unlock(&g_ar_mu); return s; }   // the field the render thread writes under g_ar_mu
static void update_sys(uint8_t *sys) { uint8_t out[16], perf[16], in[16] = {0}; assert(h_ars_Update(sys, out, sizeof out, perf, sizeof perf, in, sizeof in) == RES_OK); }
static void case_unknown_systems(void) {   // with effects: the update waits for the naming (2 ms here), and the renderer is held from then on
    ar_t *a = open_unnamed(3, 9), *b = open_unnamed(2, 8);
    namer_ar[0] = a; namer_ar[1] = b; namer_ms = 2;
    pthread_t th; assert(!pthread_create(&th, NULL, namer, NULL));
    update_sys(sys_of(a));
    assert(sys_known(a) == sys_of(a));   // it returned only once a's render thread had named it
    pthread_join(th, NULL);
    assert(sys_updates(a) == 1 && b->sys == sys_of(b));
    uint64_t c = atomic_load(&a->catchups);
    update_sys(sys_of(a)); update_sys(sys_of(a));   // nothing renders between these two: the second is held
    assert(sys_updates(a) == 3 && atomic_load(&a->catchups) >= c + 1);
    close_renderer(a); close_renderer(b);
}
static void case_unknown_plain(void) {   // without effects: nothing to wait for, the update goes to the SDK before the naming (12 ms here)
    ar_t *a = open_unnamed(0, 9), *b = open_unnamed(0, 9);
    namer_ar[0] = a; namer_ar[1] = b; namer_ms = 12;
    pthread_t th; assert(!pthread_create(&th, NULL, namer, NULL));
    update_sys(sys_of(a));
    assert(!sys_known(a));
    pthread_join(th, NULL);
    assert(sys_updates(a) == 1 && atomic_load(&a->catchups) == 0);
    close_renderer(a); close_renderer(b);
}
static void case_unknown_timeout(void) {   // with effects, never named (render threads that do not start): the update waits 15 ms, then goes to the SDK unheld, as before
    ar_t *a = open_unnamed(3, 9), *b = open_unnamed(3, 9);
    uint8_t *sa = sys_of(a);
    uint64_t t0 = now_ns();
    update_sys(sa);
    assert(now_ns() - t0 >= 15000000u && sdk_updates[sa - systems] == 1 && atomic_load(&a->catchups) == 0 && !a->sys);
    close_renderer(a); close_renderer(b);
}

// A game that waits on the renderer event between its updates (Xenoblade Chronicles 2's sound thread): an update with nothing rendered since the one before waits for the render
// thread's frame, and that frame's signal is cleared, since the update answers it. Left set, the game's next wait returned at once and every update after it waited 5 ms for a
// frame, for good. Here a thread renders one frame as the render thread does (the render lock held from the count through the SDK's signal and the wake), 3 ms into the wait
static ar_t *render_ar;
static void *one_frame(void *arg) {
    (void)arg;
    usleep(3000);
    render_lock(); atomic_fetch_add(&render_ar->renders, 1); event_set = 1; cq_popped(render_ar); render_unlock();
    return NULL;
}
static void case_event_answered(void) {
    uint8_t p[P_SIZE]; param(p, 3, 9); *(int32_t *)(p + P_DEVICE) = 0;   // as the game asks: the DSP service, with an event, so the renderer gets an event of its own
    void *handle[2]; static uint8_t game_ev[0x80];
    assert(!h_ar_Open(handle, game_ev, p, NULL, 0));
    ar_t *a = NULL;
    for (int i = 0; i < AR_MAX && !a; i++) if (g_ar[i].handle[0] == handle[0]) a = &g_ar[i];
    uint8_t *ev = rev_find(handle[0]);
    assert(a && ar_holds(a) && ev);
    a->sys = sys_of(a); render_ar = a;
    update(a);   // the first: nothing to hold for
    pthread_t th; assert(!pthread_create(&th, NULL, one_frame, NULL));
    update(a);   // nothing rendered since the first: it waits for the frame
    pthread_join(th, NULL);
    assert(sys_updates(a) == 2 && atomic_load(&a->renders) == 1 && atomic_load(&a->catchups) == 0);
    assert(clears == 1 && cleared == ev && !event_set);   // the frame's signal was answered: the game's next wait waits for the next frame
    update(a);   // no frame comes within 15 ms: a catch-up frame, and no signal to clear
    assert(sys_updates(a) == 3 && atomic_load(&a->catchups) == 1 && clears == 1);
    close_renderer(a);
}

static void run(void (*fn)(void), const char *wait) {
    pid_t pid = fork(); assert(pid >= 0);
    if (!pid) {
        unsetenv("DM_AUDREN_WAIT");
        if (wait) setenv("DM_AUDREN_WAIT", wait, 1);
        fn(); _exit(0);
    }
    int status; assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int main(void) {
    for (int i = 0; i < 24; i++) nops[i] = 0xd503201fu;   // nop
    test_effects_field();
    run(case_default, NULL);
    run(case_wait_on, "1");
    run(case_wait_off, "0");
    run(case_wait_empty, "");
    run(case_unknown_systems, NULL);
    run(case_unknown_plain, NULL);
    run(case_unknown_timeout, NULL);
    run(case_event_answered, NULL);
    puts("audren hold: effect count by layout (SDK 9+, SDK 8, unknown, out of range), renderers without effects not held, with effects held, two renderers of each kind at once, DM_AUDREN_WAIT=1/0/empty holding every renderer, updates before two renderers' systems are known, the renderer event's signal cleared once a held update answers its frame passed");
    return 0;
}
