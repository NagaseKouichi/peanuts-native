// Mod libraries (dm_mod.h): a library of its own beside the host serves observation gates no part of the host serves and may take part in the host decisions
// of dm_mod_hooks_t. After the modules are loaded, dm_mod_load looks for gates that the loaded modules name and nothing serves; only then does it open the
// mod libraries this build ships (DM_MOD_LIBS, the names the build passes in: android/host/CMakeLists.txt makes one per dm/mods/<name>) that list one of
// those gates, and calls their init. In every other run nothing is opened, and each dm_mod_* hook below gives the host's own answer (no file redirected,
// none hidden, nothing added to a commit).
// No host header but dm_mod.h and dm_input.h (dm.h brings the platform's): what it needs of the host is declared below, so its test builds on any desktop.
#include "dm_input.h"
#include "dm_mod.h"
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DM_MOD_LIBS
#define DM_MOD_LIBS ""   // a build with no mod library (the Mac host); a build off Android may name some with the variable DM_MOD_LIBS
#endif
enum { MOD_MAX = 4 };

int dm_aoc_usable(int index);   // hle_fs.c
uint64_t dm_guest_x18(void);    // hle.c, as the next ones (dm.h)
uint8_t *dm_module_base(const char *name, uint64_t *size);
const char *dm_main_build_id(void);
uint64_t vka_frame(void);   // dm/gfx/vk_android: the frame (vka_exec.c), the vertex hook and this thread's viewport request (vka_draw.c)
extern dm_mod_vertex_hook_t vka_vertex_hook;
dm_mod_vp_adjust_t *vka_vp_adjust_get(void);
int gate_obs_present(int id), gate_obs_attached(int id), gate_obs_max(void);
void gate_obs_set(int id, void (*fn)(uint64_t *regs, int param));
#define LOG(fmt, ...) ((void)fprintf(stderr, "[dm] " fmt "\n", ##__VA_ARGS__))   // as dm.h's: one fprintf call, its arguments evaluated before stderr's lock is taken (#2314)
enum { GATES = 256 };   // more than any gate number (OBS_MAX, a gate's low 8 bits)

static const dm_mod_hooks_t *g_hooks[MOD_MAX];
static _Atomic int g_nhooks;
static const char *g_loading = "";   // the library whose init runs (its log lines)

const char *dm_mod_rom_redirect(const char *rest) {
    for (int i = 0; i < g_nhooks; i++) {
        const char *alt = g_hooks[i]->rom_redirect ? g_hooks[i]->rom_redirect(rest) : NULL;
        if (alt) return alt;
    }
    return NULL;
}
void dm_mod_save_commit_extra(const char *name, const char *work_dir) {
    for (int i = 0; i < g_nhooks; i++) if (g_hooks[i]->save_commit_extra) g_hooks[i]->save_commit_extra(name, work_dir);
}
int dm_mod_save_hidden(const char *file) {
    for (int i = 0; i < g_nhooks; i++) if (g_hooks[i]->save_hidden && g_hooks[i]->save_hidden(file)) return 1;
    return 0;
}

static void host_log(const char *fmt, ...) {
    va_list a; va_start(a, fmt);
    flockfile(stderr); fputs("[dm] ", stderr); vfprintf(stderr, fmt, a); fputc('\n', stderr); funlockfile(stderr);
    va_end(a);
}
static int host_gate(const char *name, int number, void (*fn)(uint64_t *, int)) {
    if (number <= 0 || number >= gate_obs_max() || !fn || gate_obs_attached(number)) { LOG("[RED] mod %s: gate %s = %d refused (out of range or already served)", g_loading, name, number); return -1; }
    gate_obs_set(number, fn);
    LOG("mod %s: gate %s = %d", g_loading, name, number);
    return 0;
}
static int host_hooks(const dm_mod_hooks_t *h) {
    if (!h || g_nhooks >= MOD_MAX) return -1;
    g_hooks[g_nhooks] = h; g_nhooks++;
    return 0;
}
static int host_vertex_hook(dm_mod_vertex_hook_t fn) {   // one library's: a second is refused (the draw path calls one hook)
    if (!fn || (vka_vertex_hook && vka_vertex_hook != fn)) { LOG("[RED] mod %s: vertex hook refused (%s)", *g_loading ? g_loading : "library", fn ? "another library's is set" : "none given"); return -1; }
    vka_vertex_hook = fn;
    return 0;
}
static const dm_mod_host_t g_host = {
    .abi = DM_MOD_ABI, .size = sizeof(dm_mod_host_t), .log = host_log, .module_base = dm_module_base, .guest_x18 = dm_guest_x18, .pad_raw = dm_pad_raw,
    .aoc_usable = dm_aoc_usable, .gate = host_gate, .hooks = host_hooks,
    .main_build = dm_main_build_id, .frame = vka_frame, .vertex_hook = host_vertex_hook, .vp_adjust = vka_vp_adjust_get,
};

// The gates the loaded modules name that nothing serves: 1 for each in need[]
static int unserved(char need[GATES]) {
    int n = 0;
    for (int id = 1; id < gate_obs_max() && id < GATES; id++) n += need[id] = gate_obs_present(id) && !gate_obs_attached(id);
    return n;
}

void dm_mod_load(void) {
    char need[GATES] = {0};
    if (!unserved(need)) return;   // the usual run: no mod library is opened
    const char *names = DM_MOD_LIBS;
#ifndef __ANDROID__
    if (getenv("DM_MOD_LIBS")) names = getenv("DM_MOD_LIBS");   // a desktop build or a test: the libraries' paths
#endif
    char *list = strdup(names), *save = NULL;
    if (!list) { LOG("[RED] mod libraries: no memory for their list"); return; }
    for (char *name = strtok_r(list, ":", &save); name; name = strtok_r(NULL, ":", &save)) {
        void *lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (!lib) { LOG("[RED] mod %s: not opened (%s)", name, dlerror()); continue; }
        const int *gates = dlsym(lib, DM_MOD_GATES); dm_mod_init_t init = (dm_mod_init_t)dlsym(lib, DM_MOD_INIT);
        int wanted = 0;
        for (int i = 0; gates && gates[i]; i++) wanted |= gates[i] > 0 && gates[i] < GATES && need[gates[i]];
        if (!wanted || !init) { if (!init) LOG("[RED] mod %s: no %s", name, DM_MOD_INIT); dlclose(lib); continue; }   // serves none of this run's gates
        g_loading = name;
        int r = init(&g_host);
        g_loading = "";
        if (r < 0) LOG("[RED] mod %s: its init refused this host (%d)", name, r);
        else LOG("mod %s: loaded", name);
        unserved(need);
    }
    free(list);
    for (int id = 1; id < GATES; id++) if (need[id]) LOG("[RED] observation gate %d: the loaded modules name it and no part of the host or a mod library serves it (the code it stands for does not run)", id);
}
