// DRAGON BALL FighterZ (0100A250097F0000, main 1.33): the game renders at the picture's shape (Game settings › Aspect ratio: 21:9, 4:3, 10:9, 1:1 or Screen shape).
// Unreal Engine 4.19 sizes its window, its render targets, its cameras' aspect and its UI's anchors from GSystemResolution, which the r.SetRes sink sets
// (patches.tsv OBS_DBFZ_RES at main+0x1e63a34, right after the sink parsed "<w>x<h>"). The callback makes the width the shape times the height, rounded to a multiple
// of 8 (docked: 1920x1440 at 4:3, 2520x1080 at 21:9). The cameras (OBS_DBFZ_RES | 1 << 8, view_constrain): no letterbox; taller keeps the horizontal reach and sees
// more above and below, wider keeps the 16:9 height of view and sees more of the stage at the sides (its walls are the game's own). The UI: its layout comes from the
// game's own widgets, re-anchored by the pack step (dm/tools/ue_ui_aspect.py, a RomFS overlay); the vertex hook below scales full-screen 16:9 pictures to cover the window.
// The shape: DM_DBFZ_ASPECT=<w>:<h> or a ratio, else DM_VK_PICTURE_ASPECT (the launcher's Aspect ratio, Screen shape included); none or 16:9 leaves the game's size.
// Read once (the sink runs at start and at each operation mode change)
#include "dbfz.h"
#include <math.h>
#include <stdatomic.h>
#include <time.h>

#define DBFZ_MAIN_BUILD "39adb54619956c8e93d3a37777f32ece"
static _Atomic int g_win_w, g_win_h;   // the game window's size as r.SetRes set it last (the UI hook moves only what is drawn into the window itself)

static double parse_shape(const char *e) {
    if (!e || !*e) return 0;
    double w = 0, h = 0;
    if (sscanf(e, "%lf:%lf", &w, &h) == 2 && w > 0 && h > 0) return w / h;
    w = atof(e); return w > 0 ? w : 0;
}
static double shape(void) {
    static double s = -1;
    if (s >= 0) return s;
    const char *src = "DM_DBFZ_ASPECT", *e = getenv(src);
    if (!e || !*e) { src = "DM_VK_PICTURE_ASPECT"; e = getenv(src); }
    s = parse_shape(e);
    if (s && (s < 0.4 || s > 4.0)) { LOG("[RED] dbfz aspect: %s=%s is out of range (0.4 to 4): the game's own size", src, e); s = 0; }
    if (s && fabs(s - 16.0 / 9.0) < 0.01) s = 0;
    if (s) LOG("dbfz aspect: the game renders at %.4f (%s=%s)", s, src, e);
    else LOG("dbfz aspect: the game's own 16:9 size (no picture shape)");
    return s;
}
// Param 1: FMinimalViewInfo::CalculateProjectionMatrixGivenView about to read bConstrainAspectRatio (bit 0 of [x20+0x2c]); x1 the aspect axis constraint (a byte:
// 0 MaintainYFOV, 1 MaintainXFOV, 2 MajorAxisFOV). At a picture shape the game's cameras ask for 16:9 with the constraint on, which letterboxes the view inside
// the window; cleared, the projection follows the window, and MaintainXFOV keeps the fighters' horizontal reach (DM_DBFZ_AXIS=0/1/2 picks another, -1 leaves it)
// DM_DBFZ_CAM_LOG=<n> (live, DM_CTL env): logs the next n views (FMinimalViewInfo: location +0, rotation +0xc, FOV +0x18, aspect ratio +0x28) with the frame number
static void cam_log(const uint8_t *vi, int axis) {
    static unsigned n; static char last[16]; static int left;
    if (!(n++ & 63)) { const char *e = getenv("DM_DBFZ_CAM_LOG"); if (!e) e = ""; if (strncmp(e, last, sizeof last - 1)) { snprintf(last, sizeof last, "%s", e); left = atoi(e); } }
    if (left <= 0) return;
    left--; const float *v = (const float *)vi;
    LOG("dbfz cam f%llu loc %.1f %.1f %.1f rot %.2f %.2f %.2f fov %.3f aspect %.4f axis %d", (unsigned long long)vka_frame(), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[10], axis);
}
static int g_vscam = 1;   // live DM_DBFZ_VSCAM: the VS screen covers the window (1) or keeps its bands (0)
static void view_constrain(uint64_t *r) {
    uint8_t *vi = (uint8_t *)r[20];
    if (!shape()) { cam_log(vi, r[1] ? *(uint8_t *)r[1] : 255); return; }
    if (vi[0x2c] & 1) vi[0x2c] &= (uint8_t)~1;
    static int axis = -2; if (axis == -2) { const char *e = getenv("DM_DBFZ_AXIS"); axis = e && *e ? atoi(e) : 1; LOG("dbfz aspect: camera letterbox off, aspect axis %d (DM_DBFZ_AXIS)", axis); }
    if (axis >= 0 && axis <= 2 && r[1]) { uint8_t *ax = (uint8_t *)r[1]; if (*ax != axis) *ax = (uint8_t)axis; }
    cam_log(vi, r[1] ? *(uint8_t *)r[1] : 255);
    // Character select: its backdrop is a flat 16:9 card filling the fixed menu camera's view (loc 0 800 0, yaw -90, FOV 54) far behind the fighters, so another shape
    // sees black past the card (above and below it when taller, beside it when wider). Zooming until the card covers would cut the team's third fighter at the side
    // (taller) or make the fighters too big for the roster (wider), so the camera dollies: it backs off along its axis (FSceneViewProjectionData::ViewOrigin, x3) and
    // narrows its field of view by the same factor at the fighters' depth d1, which keeps the fighters' size and place while the card, at depth d2, grows until it
    // covers. The fighters keep a 1.15 zoom against 16:9 when taller (DM_DBFZ_COVER, live; the third fighter just inside), their 16:9 framing when wider. What the
    // dolly cannot cover (d2 too near) is left at the bottom: the view shifts up with the view info's off-centre projection offset (+0x550) until the card's top meets
    // the window's top. Depths measured at 21:9 (the card's width at 100, 200 and 300 back: d2 3644, 3646, 3700; the fighters' drift: 550 for a team's back member to
    // 720 for the front ones, d1 680 between). The back member then drifts at most 2 % of the width toward the middle. Live: DM_DBFZ_CS_D1 / _D2 (depths), _BACK
    // (a fixed dolly, for measuring), _SHIFT. The view info is a copy made for each projection, so its
    // fields are set afresh every time (the cam log shows the game's own values, never these)
    static unsigned cn; static float zoom = 1.15f, d1 = 680.0f, d2 = 3650.0f, back = -1.0f, shift = -1.0f;
    if (!(cn++ & 63)) { const char *e = getenv("DM_DBFZ_COVER"); zoom = e && *e ? strtof(e, NULL) : 1.15f;
                        e = getenv("DM_DBFZ_CS_D1"); d1 = e && *e ? strtof(e, NULL) : 680.0f; e = getenv("DM_DBFZ_CS_D2"); d2 = e && *e ? strtof(e, NULL) : 3650.0f;
                        e = getenv("DM_DBFZ_CS_BACK"); back = e && *e ? strtof(e, NULL) : -1.0f; e = getenv("DM_DBFZ_CS_SHIFT"); shift = e && *e ? strtof(e, NULL) : -1.0f; }
    float *v = (float *)vi, *off = (float *)(vi + 0x550);
    int w = g_win_w, h = g_win_h; double win = w > 0 && h > 0 ? (double)w / h : shape(), fw = win / (16.0 / 9.0);   // fw > 1: wider than 16:9
    int pose = v[0] == 0.0f && v[1] == 800.0f && v[2] == 0.0f && v[3] == 0.0f && v[4] == -90.0f && v[5] == 0.0f;
    if (pose && v[6] == 54.0f && win > 0 && fabs(fw - 1.0) > 0.005 && zoom >= 1.0f) {
        double z = fw < 1.0 ? zoom : 1.0 / fw, need = fw < 1.0 ? 1.0 / (fw * zoom) : fw;   // the fighters' zoom against 16:9; the card's growth that covers
        double dz = back >= 0 ? back : d2 > need * d1 * 1.001 ? d1 * d2 * (need - 1.0) / (d2 - need * d1) : 0.0;
        double got = dz > 0 && d2 > 0 ? (d1 + dz) * d2 / (d1 * (d2 + dz)) : 1.0;
        float *org = (float *)r[3];
        if (dz > 0 && org) org[1] += (float)dz;   // (yaw -90: the camera looks down -Y; backing off is +Y)
        double k = dz > 0 && org ? d1 / (d1 + dz) : 1.0;
        v[6] = (float)(2.0 * atan(tan(27.0 * M_PI / 180.0) / z * k) * 180.0 / M_PI);
        double half = fw < 1.0 ? fw * zoom * got : 1.0, sh = shift >= 0 ? shift : half < 1.0 ? 1.0 - half : 0.0;   // (taller: the card's half-height in NDC)
        if (sh > 0) off[1] = (float)-sh;
        static float said; if (said != (float)(fw + dz + sh)) { said = (float)(fw + dz + sh);
            LOG("dbfz aspect: character select camera at %.3f: fighters zoom %.3f, %.0f back (card %.3f of %.3f needed), FOV 54 → %.2f, shifted up %.3f (DM_DBFZ_COVER, DM_DBFZ_CS_*)", fw, z, dz, got, need, v[6], sh); }
    }
    // Wider than 16:9: the game's cameras keep their 16:9 height of view (MaintainXFOV with the horizontal FOV widened by the shape's factor), so the fight is framed as
    // at 16:9 and more of the stage shows at the sides; the walls and the camera's limits are the game's own
    else if (fw > 1.005 && !pose && v[6] > 1.0f && v[6] < 170.0f)
        v[6] = (float)(2.0 * atan(tan(v[6] * M_PI / 360.0) * fw) * 180.0 / M_PI);
    // Taller: the VS screen (the teams' line-up before a battle) is a scene of its own seen by a camera at the origin with no rotation and a FOV of 90; at a taller window
    // it left bands of about 100 rows above and below. It keeps the 16:9 height of view instead (its horizontal FOV narrowed by f), so its picture covers the window
    // with its sides cut, about as much as 16:9 itself cuts of the plates (ui_element scales the VS screen's dragon balls the same way). DM_DBFZ_VSCAM=0 (live) leaves it
    else if (fw < 0.995 && v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f && v[3] == 0.0f && v[4] == 0.0f && v[5] == 0.0f && v[6] == 90.0f && g_vscam)
        v[6] = (float)(2.0 * atan(tan(45.0 * M_PI / 180.0) * fw) * 180.0 / M_PI);
}
// x29 = sp + 0x30 in the sink: the parsed width at [sp+0xc], the height at [sp+8]
static void ui_attach_once(void);
static void res_parsed(uint64_t *r, int param) {
    if (strcmp(dm_main_build(), DBFZ_MAIN_BUILD)) return;
    ui_attach_once();
    if (param == 1) { view_constrain(r); return; }
    double s = shape(); if (!s) return;
    int32_t *pw = (int32_t *)(r[29] - 0x24), *ph = (int32_t *)(r[29] - 0x28);
    int32_t w = *pw, h = *ph;
    if (w <= 0 || h <= 0 || fabs((double)w / h - 16.0 / 9.0) > 0.02) return;   // only the game's 16:9 sizes
    // Docked, the game renders 1440 rows instead of 1080 at a picture shape (1920x1440 at 4:3, downsampled to the screen): the Retroid Pocket Nova's Adreno 740 draws a
    // battle in 7-8 ms there (5 ms at 1440x1080), 60 fps held. DM_DBFZ_HEIGHT=<rows> picks another height (1080: the game's own)
    static int want_h = -1;
    if (want_h < 0) { const char *e = getenv("DM_DBFZ_HEIGHT"); want_h = e && *e ? atoi(e) : 1440; if (want_h < 360 || want_h > 2160) want_h = 1080;
                      LOG("dbfz aspect: docked height %d (DM_DBFZ_HEIGHT)", want_h); }
    if (want_h && h == 1080 && s < 16.0 / 9.0) { h = want_h; *ph = h; }   // (wider: the game's 1080 rows, already more pixels than its 1920x1080)
    int32_t nw = (int32_t)lround(h * s / 8.0) * 8;
    if (nw < 64) return;
    *pw = nw; g_win_w = nw; g_win_h = h;
    static int32_t last; if (last != nw * 4096 + h) { last = nw * 4096 + h; LOG("dbfz aspect: r.SetRes %dx%d → %dx%d", w, h, nw, h); }
}

// ---------- The UI at the picture's shape ----------
// The layout itself comes from the game's widgets: every screen is laid out on a fixed 3840x2160 frame in the middle of the window, and the pack step re-anchors the
// game's own widget packages so that a taller window lays the UI out to its edges (dm/tools/ue_ui_aspect.py: a patch pak, the RomFS overlay the launcher passes at any
// shape but 16:9). What the widgets cannot do is make a 16:9 picture cover another shape: a frame-sized Image (the title's art, the menus' backgrounds) keeps its 16:9
// size, centred. Those are scaled here about the window's centre until they cover it (their sides cut when taller, their top and bottom when wider), before the GPU
// reads them. Slate draws them with a plain ortho of the window (FSlateVertex: 40 bytes, the position at +24); an element is a run of triangles over a contiguous range of
// vertices. Slate rebuilds its vertices every frame; the y written last for an address is remembered, so a vertex is never scaled twice (a batch drawn again, a buffer kept).
// DM_DBFZ_UI=0 (live) leaves the pictures as the game draws them; DM_DBFZ_UI_LOG=<n> (live) logs the next n elements' boxes; DM_DBFZ_UI_VS adds vertex shader keys (hex,
// comma-separated)
static uint64_t g_ui_vs[16] = {0x7856974beed8b7acull, 0x90e62c0c44b5e135ull}; static int g_ui_nvs = 2;
static int g_ui_on = 1, g_ui_logleft;
static void ui_live(void) {
    static unsigned n; static char last[16];
    if (n++ & 255) return;
    const char *e = getenv("DM_DBFZ_UI"); g_ui_on = !(e && *e == '0');
    e = getenv("DM_DBFZ_UI_LOG"); if (!e) e = "";
    if (strncmp(e, last, sizeof last - 1)) { snprintf(last, sizeof last, "%s", e); if (atoi(e) > 0) g_ui_logleft = atoi(e); }
    e = getenv("DM_DBFZ_VSCAM"); g_vscam = !(e && *e == '0');
}
enum { UI_SEEN = 1 << 16 };
static _Atomic uint64_t g_ui_seen[UI_SEEN];   // address >> 2 << 32 | the y bits written there
static int ui_is_slate(uint64_t vs) { for (int i = 0; i < g_ui_nvs; i++) if (g_ui_vs[i] == vs) return 1; return 0; }
static int ui_done(uint64_t a, uint32_t ybits) {
    uint64_t e = atomic_load_explicit(&g_ui_seen[(a >> 3) & (UI_SEEN - 1)], memory_order_relaxed);
    return (uint32_t)(e >> 32) == (uint32_t)(a >> 2) && (uint32_t)e == ybits;
}
static void ui_mark(uint64_t a, uint32_t ybits) { atomic_store_explicit(&g_ui_seen[(a >> 3) & (UI_SEEN - 1)], (uint64_t)(uint32_t)(a >> 2) << 32 | ybits, memory_order_relaxed); }
// s: the window's shape over 16:9 (below 1 taller, above 1 wider)
static void ui_element(uint64_t vb, int64_t lo, int64_t hi, float W, float H, float s) {
    if (lo < 0 || hi < lo || hi - lo > 4096) return;
    float *y0p = (float *)(vb + (uint64_t)lo * 40 + 28);
    uint32_t b0; memcpy(&b0, y0p, 4);
    if (ui_done((uint64_t)y0p, b0)) return;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (int64_t v = lo; v <= hi; v++) { float y = *(float *)(vb + (uint64_t)v * 40 + 28), x = *(float *)(vb + (uint64_t)v * 40 + 24);
                                         if (!(y == y) || !(x == x) || y < -4 * H || y > 5 * H) return;
                                         if (y < y0) y0 = y; if (y > y1) y1 = y; if (x < x0) x0 = x; if (x > x1) x1 = x; }
    // A 16:9 picture: taller, the window's width and 16:9 tall, anywhere up the window (a movie's image is anchored at the top left: it showed at the top with black
    // below); it is scaled about its own centre and moved to the window's. Up to 1.1 times 16:9 tall and 1.35 times as wide: the Arcade map's field is drawn
    // 3840x2304 and its grid 5000x2304 (left as they were, they ended 0.1 of the window short of the top and bottom edges)
    float bw = s > 1.0f ? H * 16.0f / 9.0f : W, bh = s > 1.0f ? H : W * 9.0f / 16.0f, k = s > 1.0f ? s : 1.0f / s, cx = W * 0.5f, cy = H * 0.5f, w = x1 - x0, h = y1 - y0;
    // Wider, a full-height picture about 16:9 wide (up to 1.2 times: the title's art is drawn 2048 wide at 1080 rows) that spans the centred 16:9 band, or one
    // the size of the 16:9 frame anywhere across (a frame-sized image anchored at the left: the title's sky), is scaled about its own centre to the window's
    float py = (y0 + y1) * 0.5f, px = (x0 + x1) * 0.5f;
    int pic = g_ui_on && (s > 1.0f
              ? w >= 0.98f * bw && w <= 1.2f * bw && h >= 0.95f * H && ((x0 <= cx - 0.49f * bw && x1 >= cx + 0.49f * bw) || (w <= 1.02f * bw && h <= 1.05f * H && y0 >= -0.02f * H))
              : w >= 0.98f * bw && w <= 1.35f * bw && h >= 0.97f * bh && h <= 1.1f * bh && fabsf(px - cx) < 0.03f * W && y0 >= -0.02f * H && y1 <= 1.02f * H);
    if (g_ui_logleft > 0) { g_ui_logleft--; LOG("dbfz ui el %c %.0fx%.0f %#llx v%lld+%lld x %.1f-%.1f y %.1f-%.1f", pic ? 'C' : '-', W, H, (unsigned long long)vb, (long long)lo, (long long)(hi - lo + 1), x0, x1, y0, y1); }
    if (!pic) return;
    for (int64_t v = lo; v <= hi; v++) {
        float *xp = (float *)(vb + (uint64_t)v * 40 + 24), *yp = xp + 1, y = (*yp - py) * k + cy; uint32_t b; memcpy(&b, &y, 4);
        *xp = (*xp - px) * k + cx; *yp = y; ui_mark((uint64_t)yp, b);
    }
}
// The game's own 2D layer (not Slate: the help bar, the title's Play online / offline menu, the team lists, the loading icon drawn while a screen loads, fades) is
// laid out on 16:9 and drawn stretched to the window: at 4:3 its letters, icons and windows stood 4/3 too tall (the loading icon's circle an upright oval). Its
// draws are scaled back to 16:9 proportions: taller, its height about the centre of the group the draw belongs to (below), or about the help line for the help
// bar, so every piece stays where the game puts it and a menu's pieces stay together; wider, its width about the window's centre, so the layer keeps its 16:9
// layout in the middle band like the menus (each draw about its own centre pulled a help line's text away from the button icons drawn between its words). A
// single draw over 0.3 of the height, or one over 0.9 of the width that is no help bar's band (a fade, the loading screen's black) is left as the game draws it:
// anchoring the layer's pieces at edges instead (v64: the top half to the top, the rest to the help line) split lists and menus and left fades with gaps.
// Its space is the window over 10 (192x144 at 1920x1440). Taken once from the widest draw seen (v83 and before), it grew for good when a piece slid in past the
// right edge, somewhere in a long session: every later decision used a wrong height (fades no longer across the window joined menus and were squeezed into
// partial black, the pause menu stayed stretched, help bars sat 30-40 rows too high over the rosters above them).
// The draw is not rewritten: the game may write a buffer for its next frame before the GPU has read the one scaled for this frame (v64-v72 rewrote the
// vertices: the button icons of the help lines showed at their stretched size every other frame and trembled). The hook reads the draw's box and asks
// the renderer for this draw's viewport squeezed about the box's centre (the host table's vp_adjust, dm_mod.h), which travels with the draw in the command buffer.
// Vertices: 48 bytes, x y at +0.
enum { NATIVE_STRIDE = 48 };
static const uint64_t NATIVE_VS = 0xa70368370bfa7097ull;
static int g_native_wide;   // draws past the layer's width named so far
// Groups: a menu is several draws (the pause menu: its panel, the list's text, the highlight bar, the cursor's orb, the title), and the list's text comes as one draw
// or in pieces from frame to frame. Scaled each about its own centre, the pieces parted (the bar off its row) and a tall list was left stretched in one frame and
// scaled in the next (the pause menu trembled). Draws whose boxes touch form a group, made from the previous frame's draws (a menu stands still from one frame to the
// next; its first frame scales each draw about its own centre), and every draw of a group is scaled about the group's centre, as one picture: the menu keeps its 16:9
// layout and proportions in its place. Draws across the window (fades, the bands behind a help line, wipes) never join a group: they would tie the whole layer
// together. A group over 0.7 of the height is not one menu: its draws keep the rule for single draws.
// The help bar: the band across the window behind the help line, its text and button icons. The UI's widgets keep the pieces set above the help bar (the
// character select's roster) at their 16:9 distance from a line at 0.855 of the window's height (game.tsv ue_ui_bottom_line), so the help bar is scaled about
// that line too: the band and the text keep their 16:9 distances to the roster (the band left as drawn stood 4/3 as tall and its top lay over the roster's last
// row; each about its own centre, the text sat lower than at 16:9). A band is a draw across the window under 0.15 of the height, its centre between 0.75 and 0.97;
// one touching another thin draw across the window just as wide in the previous frame is a strip of a wipe and stays as drawn (the character select's
// buttons have a narrower bar of their own under the band: both are the help bar's). A group lying on such a band takes the line, and so does a group centred
// across the window in the help bar's rows (0.83-0.98 of the height, under 0.12 tall, a line at least a quarter as wide: the results' small Next keeps its own
// centre, under the dialogue) without one: the battle's Attention dialog has a help line with no band,
// and the pause menu's band fades out a few frames before its text (as a group of its own the text dropped 17 rows for those frames).
#define NATIVE_LINE 0.855f
enum { NB_MAX = 512, NA_MAX = 32 };
struct nbox { float x0, x1, y0, y1; };
static struct nbox g_nb_cur[NB_MAX], g_nb_grp[NB_MAX]; static int g_nb_ncur, g_nb_ngrp; static uint64_t g_nb_frame;
static struct nbox g_na_cur[NA_MAX], g_na_prev[NA_MAX]; static int g_na_ncur, g_na_nprev;   // draws across the window, this frame and the previous one
static int nbox_touch(const struct nbox *a, const struct nbox *b, float m) { return !(a->x0 > b->x1 + m || b->x0 > a->x1 + m || a->y0 > b->y1 + m || b->y0 > a->y1 + m); }
static int nbox_same(const struct nbox *a, const struct nbox *b) { return fabsf(a->x0 - b->x0) < 0.2f && fabsf(a->x1 - b->x1) < 0.2f && fabsf(a->y0 - b->y0) < 0.2f && fabsf(a->y1 - b->y1) < 0.2f; }
static int native_band(const struct nbox *b, float Ws, float Hs) {   // a help bar's band (above), from the previous frame's draws across the window
    float h = b->y1 - b->y0, c = (b->y0 + b->y1) * 0.5f;
    if (b->x1 - b->x0 < 0.9f * Ws || h >= 0.15f * Hs || c < 0.75f * Hs || c > 0.97f * Hs) return 0;
    for (int i = 0; i < g_na_nprev; i++)   // (a full-window layer, the pause's dimming, is no strip)
        if (g_na_prev[i].y1 - g_na_prev[i].y0 < 0.5f * Hs && fabsf(g_na_prev[i].x0 - b->x0) < 0.5f && fabsf(g_na_prev[i].x1 - b->x1) < 0.5f && !nbox_same(b, &g_na_prev[i])
            && nbox_touch(b, &g_na_prev[i], 0.005f * Hs)) return 0;
    return 1;
}
static int native_on_band(const struct nbox *g, float Ws, float Hs) {   // a group or draw lying on a band of the previous frame
    for (int i = 0; i < g_na_nprev; i++) if (nbox_touch(g, &g_na_prev[i], 0.0f) && native_band(&g_na_prev[i], Ws, Hs)) return 1;
    return 0;
}
static void native_groups(float m) {   // the previous frame's boxes (g_nb_cur) → its groups (g_nb_grp)
    memcpy(g_na_prev, g_na_cur, sizeof g_na_cur); g_na_nprev = g_na_ncur; g_na_ncur = 0;
    int par[NB_MAX], n = g_nb_ncur;
    for (int i = 0; i < n; i++) par[i] = i;
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
        const struct nbox *a = &g_nb_cur[i], *b = &g_nb_cur[j];
        if (a->x0 > b->x1 + m || b->x0 > a->x1 + m || a->y0 > b->y1 + m || b->y0 > a->y1 + m) continue;
        int ra = i, rb = j; while (par[ra] != ra) ra = par[ra]; while (par[rb] != rb) rb = par[rb]; if (ra != rb) par[ra] = rb;
    }
    g_nb_ngrp = 0;
    for (int i = 0; i < n; i++) {
        int r = i; while (par[r] != r) r = par[r];
        if (r != i) continue;
        struct nbox g = g_nb_cur[i];
        for (int j = 0; j < n; j++) { int q = j; while (par[q] != q) q = par[q]; if (q != i) continue;
                                      const struct nbox *b = &g_nb_cur[j]; if (b->x0 < g.x0) g.x0 = b->x0; if (b->x1 > g.x1) g.x1 = b->x1; if (b->y0 < g.y0) g.y0 = b->y0; if (b->y1 > g.y1) g.y1 = b->y1; }
        g_nb_grp[g_nb_ngrp++] = g;
    }
    g_nb_ncur = 0;
}
static void native_draw(uint64_t vb, uint64_t ib, int itype, int32_t bv, int32_t first, int32_t count, float vpw, float vph) {
    ui_live();
    double s = shape(); if (!g_ui_on || !s || fabs(s - 16.0 / 9.0) < 0.01 || vph < 64) return;
    if (fabsf(vpw - (float)g_win_w) > 1.5f || fabsf(vph - (float)g_win_h) > 1.5f) return;
    int64_t lo = INT64_MAX, hi = -1;
    for (int32_t t = 0; t < count; t++) {
        int64_t v = !ib ? (int64_t)first + t : itype == 1 ? (int64_t)bv + ((const uint16_t *)ib)[t] : itype == 2 ? (int64_t)bv + ((const uint32_t *)ib)[t] : (int64_t)bv + ((const uint8_t *)ib)[t];
        if (v < lo) lo = v; if (v > hi) hi = v;
    }
    if (hi < lo || hi - lo > 65536) return;
    int taller = s < 16.0 / 9.0;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (int64_t v = lo; v <= hi; v++) { const float *p = (const float *)(vb + (uint64_t)v * NATIVE_STRIDE);
                                         if (!(p[0] == p[0]) || !(p[1] == p[1])) return;
                                         if (p[0] < x0) x0 = p[0]; if (p[0] > x1) x1 = p[0]; if (p[1] < y0) y0 = p[1]; if (p[1] > y1) y1 = p[1]; }
    float Ws = vpw / 10.0f, Hs = vph / 10.0f;
    if (x1 > 1.02f * Ws && g_native_wide < 8) {   // a draw reaching past the layer's right edge (a piece sliding in): named a few times
        g_native_wide++; LOG("dbfz ui native: a draw reaches x %.1f-%.1f y %.1f-%.1f, past the layer's width %.0f", x0, x1, y0, y1, Ws);
    }
    int across = x1 - x0 >= 0.9f * Ws || y1 - y0 >= 0.9f * Hs;
    uint64_t fr = vka_frame();
    if (fr != g_nb_frame) { g_nb_frame = fr; native_groups(0.01f * Hs); }
    struct nbox me = {x0, x1, y0, y1};
    if (!across && g_nb_ncur < NB_MAX) g_nb_cur[g_nb_ncur++] = me;
    if (across && g_na_ncur < NA_MAX) g_na_cur[g_na_ncur++] = me;
    const struct nbox *G = NULL; float best = 0.0f;
    if (taller && !across)
        for (int i = 0; i < g_nb_ngrp; i++) {   // the previous frame's group this draw lies in (most overlap: a menu sliding in has moved a little since)
            const struct nbox *g = &g_nb_grp[i];
            float ow = fminf(x1, g->x1) - fmaxf(x0, g->x0), oh = fminf(y1, g->y1) - fmaxf(y0, g->y0);
            if (ow >= 0.0f && oh >= 0.0f && ow * oh + 1e-3f > best && g->y1 - g->y0 <= 0.7f * Hs) { best = ow * oh + 1e-3f; G = g; }
        }
    char how = G ? 'G' : 'O';
    if (!G && (y1 - y0 >= 0.3f * Hs || across)) how = '-';
    const struct nbox *gb = G ? G : &me;
    int helprow = gb->y0 >= 0.83f * Hs && gb->y1 <= 0.98f * Hs && gb->y1 - gb->y0 < 0.12f * Hs && gb->x1 - gb->x0 >= 0.25f * Ws && fabsf((gb->x0 + gb->x1) * 0.5f - 0.5f * Ws) < 0.1f * Ws;
    if (taller && (across ? native_band(&me, Ws, Hs) : (native_on_band(gb, Ws, Hs) || helprow))) how = 'L';
    if (g_ui_logleft > 0) { g_ui_logleft--; LOG("dbfz ui native %c f%llu %#llx v%lld %llu verts x %.1f-%.1f y %.1f-%.1f in %.0fx%.0f%s", how, (unsigned long long)fr, (unsigned long long)vb, (long long)lo, (unsigned long long)(hi - lo + 1), x0, x1, y0, y1, Ws, Hs, G ? "" : " (own)");
                            if (G) LOG("dbfz ui native   group y %.1f-%.1f x %.1f-%.1f", G->y0, G->y1, G->x0, G->x1); }
    if (how == '-') return;
    float k = taller ? (float)(s / (16.0 / 9.0)) : (float)((16.0 / 9.0) / s);
    float a = !taller ? 0.5f * Ws : how == 'L' ? NATIVE_LINE * Hs : G ? (G->y0 + G->y1) * 0.5f : (y0 + y1) * 0.5f;
    dm_mod_vp_adjust_t *vp = dbfz_host->vp_adjust();   // this thread's request for the draw (one call, only for a draw it squeezes)
    vp->fx = taller ? 0.5f : a / Ws; vp->fy = taller ? a / Hs : 0.5f;
    vp->kx = taller ? 1.0f : k; vp->ky = taller ? k : 1.0f; vp->on = 1;
}
static void ui_hook(uint64_t vs, uint64_t vb, uint32_t stride, uint64_t ib, int itype, int32_t bv, int32_t first, int32_t count, float vpw, float vph) {
    if (stride != 40 && vb && count >= 3 && g_ui_logleft > 0 && stride >= 16 && stride <= 64) {   // other vertices while the element log runs: the draw's x y box
        g_ui_logleft--; float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
        for (int32_t t = 0; t < count && t < 4096; t++) {
            int64_t v = !ib ? (int64_t)first + t : itype == 1 ? (int64_t)bv + ((const uint16_t *)ib)[t] : itype == 2 ? (int64_t)bv + ((const uint32_t *)ib)[t] : (int64_t)bv + ((const uint8_t *)ib)[t];
            const float *p = (const float *)(vb + (uint64_t)v * stride); if (p[0] < x0) x0 = p[0]; if (p[0] > x1) x1 = p[0]; if (p[1] < y0) y0 = p[1]; if (p[1] > y1) y1 = p[1];
        }
        LOG("dbfz ui other vs %016llx stride %u n %d%s into %.0fx%.0f: x %.1f-%.1f y %.1f-%.1f", (unsigned long long)vs, stride, count, ib ? " indexed" : "", vpw, vph, x0, x1, y0, y1);
    }
    if (vs == NATIVE_VS && stride == NATIVE_STRIDE && vb && count >= 3) { native_draw(vb, ib, itype, bv, first, count, vpw, vph); return; }
    if (stride != 40 || !vb || count < 3) return;
    if (!ui_is_slate(vs)) {   // another shader on 40-byte vertices: named once while the element log runs (a Slate shader to add to the list)
        static uint64_t told[32]; static int nt;
        if (g_ui_logleft > 0 && nt < 32) { int k = 0; while (k < nt && told[k] != vs) k++; if (k == nt) { told[nt++] = vs; LOG("dbfz ui: vertex shader %016llx draws 40-byte vertices into %.0fx%.0f (not hooked)", (unsigned long long)vs, vpw, vph); } }
        return;
    }
    ui_live();
    double s = shape(); if (!s || fabs(s - 16.0 / 9.0) < 0.01 || vph < 64) return;
    if (fabsf(vpw - (float)g_win_w) > 1.5f || fabsf(vph - (float)g_win_h) > 1.5f) return;   // an offscreen target (the character select's 16:9 picture): its own layout
    float fs = (float)(s / (16.0 / 9.0));
    int64_t lo = -1, hi = -1;
    for (int32_t t = 0; t + 2 < count; t += 3) {
        int64_t v[3];
        for (int k = 0; k < 3; k++) {
            if (!ib) v[k] = (int64_t)first + t + k;
            else if (itype == 1) v[k] = (int64_t)bv + ((const uint16_t *)ib)[t + k];
            else if (itype == 2) v[k] = (int64_t)bv + ((const uint32_t *)ib)[t + k];
            else v[k] = (int64_t)bv + ((const uint8_t *)ib)[t + k];
        }
        int64_t tl = v[0] < v[1] ? (v[0] < v[2] ? v[0] : v[2]) : (v[1] < v[2] ? v[1] : v[2]), th = v[0] > v[1] ? (v[0] > v[2] ? v[0] : v[2]) : (v[1] > v[2] ? v[1] : v[2]);
        if (lo >= 0 && tl <= hi && th >= lo) { if (tl < lo) lo = tl; if (th > hi) hi = th; continue; }   // shares the run's range: the same element
        if (lo >= 0) ui_element(vb, lo, hi, vpw, vph, fs);
        lo = tl; hi = th;
    }
    if (lo >= 0) ui_element(vb, lo, hi, vpw, vph, fs);
}
static void ui_init(void) {
    const char *e;
    if ((e = getenv("DM_DBFZ_UI_VS")) && *e) for (const char *p = e; *p && g_ui_nvs < 16; ) { char *q; uint64_t k = strtoull(p, &q, 16); if (q == p) break; g_ui_vs[g_ui_nvs++] = k; p = *q == ',' ? q + 1 : q; }
    dbfz_host->vertex_hook(ui_hook);
}

int dbfz_aspect_attach(void) { return dbfz_host->gate("OBS_DBFZ_RES", OBS_DBFZ_RES, res_parsed); }   // mod_dbfz.c's init
// The UI hook is attached at the first r.SetRes of main 1.33 (the library is opened for any build whose modules name the gate)
static void ui_attach_once(void) { static int done; if (!done) { done = 1; ui_init(); } }
