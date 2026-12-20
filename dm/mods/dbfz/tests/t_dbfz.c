// The DRAGON BALL FighterZ mod library (dbfz_aspect.c, mod_dbfz.c) against a host table of the test's (dm/host/dm_mod.h): t_dbfz <shape> with the shape as the
// launcher passes it (DM_VK_PICTURE_ASPECT; "none" unset, "other-build" 4:3 with another main build). Its init registers gate 37 by name and number and refuses a
// table of another ABI or one too short for the fields it uses; at main 1.33 the r.SetRes gate makes the width the shape times the height (1440 rows docked when
// taller), the camera gate clears the letterbox and picks MaintainXFOV, the first r.SetRes sets the vertex hook, and a 2D-layer draw asks for its viewport through
// vp_adjust; at another build, 16:9 or no shape nothing changes
#include "../dbfz_aspect.c"
#include "../mod_dbfz.c"
#include <assert.h>
#include <stdarg.h>

static const char *t_build = DBFZ_MAIN_BUILD;
static void (*t_gate_fn)(uint64_t *, int); static int t_gate_no; static dm_mod_vertex_hook_t t_hook; static dm_mod_vp_adjust_t t_vp; static int t_vp_calls;
static void t_log(const char *fmt, ...) { va_list a; va_start(a, fmt); vfprintf(stderr, fmt, a); fputc('\n', stderr); va_end(a); }
static int t_gate(const char *name, int number, void (*fn)(uint64_t *, int)) { assert(!strcmp(name, "OBS_DBFZ_RES")); t_gate_no = number; t_gate_fn = fn; return 0; }
static const char *t_main_build(void) { return t_build; }
static uint64_t t_frame_no = 1;
static uint64_t t_frame(void) { return t_frame_no; }
static int t_vertex_hook(dm_mod_vertex_hook_t fn) { t_hook = fn; return 0; }
static dm_mod_vp_adjust_t *t_vp_adjust(void) { t_vp_calls++; return &t_vp; }
static const dm_mod_host_t t_host = {.abi = DM_MOD_ABI, .size = sizeof(dm_mod_host_t), .log = t_log, .gate = t_gate, .main_build = t_main_build, .frame = t_frame,
                                     .vertex_hook = t_vertex_hook, .vp_adjust = t_vp_adjust};

static void set_res(int32_t w, int32_t h, int32_t *ow, int32_t *oh) {   // the sink's frame: x29 - 0x24 the width, x29 - 0x28 the height
    int32_t fr[16] = {0}; uint64_t r[32] = {0}; uint8_t *x29 = (uint8_t *)fr + 0x30;
    *(int32_t *)(x29 - 0x24) = w; *(int32_t *)(x29 - 0x28) = h; r[29] = (uint64_t)(uintptr_t)x29;
    t_gate_fn(r, 0);
    *ow = *(int32_t *)(x29 - 0x24); *oh = *(int32_t *)(x29 - 0x28);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *a = argv[1]; int other = !strcmp(a, "other-build");
    unsetenv("DM_DBFZ_ASPECT"); unsetenv("DM_DBFZ_HEIGHT");
    if (strcmp(a, "none")) setenv("DM_VK_PICTURE_ASPECT", other ? "4:3" : a, 1); else unsetenv("DM_VK_PICTURE_ASPECT");
    if (other) t_build = "0123456789abcdef0123456789abcdef";
    assert(dm_mod_gates[0] == OBS_DBFZ_RES && !dm_mod_gates[1]);
    dm_mod_host_t bad = t_host; bad.abi = DM_MOD_ABI + 1; assert(dm_mod_init(&bad) < 0 && !t_gate_fn);
    bad = t_host; bad.size = (uint32_t)offsetof(dm_mod_host_t, main_build); assert(dm_mod_init(&bad) < 0 && !t_gate_fn);   // a host without the fields it uses
    assert(dm_mod_init(&t_host) == 0 && t_gate_fn && t_gate_no == 37);
    int32_t w, h;
    struct { const char *shape; int32_t hw, hh, dw, dh; } want[] = {   // handheld 1280x720 and docked 1920x1080 as the game asks, and what it gets
        {"4:3", 960, 720, 1920, 1440}, {"21:9", 1680, 720, 2520, 1080}, {"1:1", 720, 720, 1440, 1440}, {"16:9", 1280, 720, 1920, 1080}, {"none", 1280, 720, 1920, 1080},
        {"other-build", 1280, 720, 1920, 1080}};
    int found = 0;
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) if (!strcmp(want[i].shape, a)) {
        found = 1;
        set_res(1280, 720, &w, &h); assert(w == want[i].hw && h == want[i].hh);
        set_res(1920, 1080, &w, &h); assert(w == want[i].dw && h == want[i].dh);
        set_res(1024, 1024, &w, &h); assert(w == 1024 && h == 1024);   // not one of the game's 16:9 sizes: left alone
    }
    assert(found);
    // the camera gate (parameter 1): a fight's view, the letterbox bit set and MaintainYFOV asked
    uint8_t vi[0x600] = {0}; float *v = (float *)vi; v[0] = 100; v[1] = -300; v[6] = 60; vi[0x2c] = 1; uint8_t axis = 0; float org[3] = {0, 800, 0};
    uint64_t r[32] = {0}; r[20] = (uint64_t)(uintptr_t)vi; r[1] = (uint64_t)(uintptr_t)&axis; r[3] = (uint64_t)(uintptr_t)org;
    t_gate_fn(r, 1);
    int changes = !other && strcmp(a, "16:9") && strcmp(a, "none");
    if (!changes) { assert(vi[0x2c] == 1 && axis == 0 && v[6] == 60); if (other) assert(!t_hook); return 0; }
    assert(vi[0x2c] == 0 && axis == 1);
    if (!strcmp(a, "21:9")) assert(fabs(v[6] - 2.0 * atan(tan(M_PI / 6) * (2520.0 / 1080 / (16.0 / 9))) * 180 / M_PI) < 1e-3); else assert(v[6] == 60);   // wider: the horizontal FOV widened by the window over 16:9 (the same 16:9 height of view)
    // the vertex hook, set at the first r.SetRes; a 2D-layer draw (48-byte vertices) in the help bar's rows asks for its viewport once, squeezed about the help line
    assert(t_hook == ui_hook);
    set_res(1920, 1080, &w, &h);
    float vb[6 * 12] = {0}, x0 = 0.3f * w / 10, x1 = 0.7f * w / 10, y0 = 0.87f * h / 10, y1 = 0.92f * h / 10, xs[6] = {x0, x1, x1, x0, x1, x0}, ys[6] = {y0, y0, y1, y0, y1, y1};
    for (int k = 0; k < 6; k++) { vb[k * 12] = xs[k]; vb[k * 12 + 1] = ys[k]; }
    t_vp_calls = 0; t_hook(NATIVE_VS, (uint64_t)(uintptr_t)vb, NATIVE_STRIDE, 0, -1, 0, 0, 6, (float)w, (float)h);
    assert(t_vp_calls == 1 && t_vp.on == 1);
    double s = (double)w / h;
    if (s < 16.0 / 9.0) assert(t_vp.kx == 1.0f && fabsf(t_vp.ky - (float)(s / (16.0 / 9.0))) < 1e-6f && fabsf(t_vp.fy - NATIVE_LINE) < 1e-5f);
    else assert(t_vp.ky == 1.0f && fabsf(t_vp.kx - (float)((16.0 / 9.0) / s)) < 1e-6f && fabsf(t_vp.fx - 0.5f) < 1e-5f);
    // a draw of other vertices: no request
    t_vp = (dm_mod_vp_adjust_t){0}; t_vp_calls = 0; t_hook(1, (uint64_t)(uintptr_t)vb, 32, 0, -1, 0, 0, 6, (float)w, (float)h); assert(!t_vp_calls && !t_vp.on);
    return 0;
}
