// A mod library's interface with the host (hle_mod.c). A mod library is a shared library of its own beside libnxhost (dm/mods/<name>/*.c, built as
// libpn_mod_<name>.so) that serves observation gates no part of the host serves, and may take part in a few host decisions (the hooks below). The host
// opens one only when the loaded modules name a gate that no part of the host serves and the library lists that gate (dm_mod_gates); in every other run no
// mod library is opened and every hook gives the host's own answer. The library reaches the host only through the table it is given: it links against
// nothing of libnxhost. This header is plain C with no host header, so a mod and its tests build without the host.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define DM_MOD_ABI 1   // raised when a field changes meaning; new fields go at the end (size grows: a library built before them checks a smaller size and still loads)

// The hooks: each may be NULL. rom_redirect: another RomFS path to look for in the overlay folders first (served only when one has it), or NULL for the path
// as asked. save_commit_extra: writes the library's own file into a save's working folder before it is committed (name: the mount). save_hidden: 1 when a
// file in a listed folder is the library's own and not the game's (left out of the game's directory lists)
typedef struct dm_mod_hooks {
    const char *(*rom_redirect)(const char *rest);
    void (*save_commit_extra)(const char *name, const char *work_dir);
    int (*save_hidden)(const char *file);
} dm_mod_hooks_t;

// A hook on each draw the renderer replays (dm/gfx/vk_android/vka_draw.c), before the GPU reads its vertices: the vertex shader's key, stream 0's guest address and
// stride, the index buffer (0: not indexed), its type (0 u8, 1 u16, 2 u32; -1 none), the base vertex, the first vertex of a draw that is not indexed, the count, and
// the viewport's size. It runs on the thread that records the draw; it may rewrite the vertices in guest memory, or ask for the draw's viewport to be changed instead
typedef void (*dm_mod_vertex_hook_t)(uint64_t vs, uint64_t vb, uint32_t stride, uint64_t ib, int itype, int32_t bv, int32_t first, int32_t count, float vpw, float vph);
// What a vertex hook may ask of the draw it was called for, in place of rewriting vertices the game may write again before the GPU reads them: the viewport scaled
// about a point, given as fractions of the viewport from its left and top edges (fx, fy), by kx across and ky down. on = 1 asks it; the renderer applies it to this
// draw only and clears on. One per recording thread (vp_adjust below)
typedef struct dm_mod_vp_adjust { int on; float fx, fy, kx, ky; } dm_mod_vp_adjust_t;

typedef struct dm_mod_host {
    uint32_t abi, size;                                                    // DM_MOD_ABI, sizeof(dm_mod_host_t)
    void (*log)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // one line of the host's log
    uint8_t *(*module_base)(const char *name, uint64_t *size);              // a loaded module's base ("main") and size, NULL when there is none
    uint64_t (*guest_x18)(void);                                           // the guest's x18 at a gate (the rewriter keeps it in the thread's slot)
    void (*pad_raw)(uint32_t *npad, uint64_t *buttons, int32_t axes[4]);   // player 1's controller as read last
    int (*aoc_usable)(int index);                                          // add-on content index is there and opens
    // An observation gate's handler, by its name and its pinned number (peanuts/obs-gates.tsv): 0, or -1 when the number is out of range or already served
    int (*gate)(const char *name, int number, void (*fn)(uint64_t *regs, int param));
    int (*hooks)(const dm_mod_hooks_t *hooks);                             // 0, or -1 when the host has no room for another library's hooks
    // Appended in ABI 1 (a library built before them checks the smaller size it knows and never reads them; one that uses them checks size covers them):
    const char *(*main_build)(void);                                       // the main module's build ID as hex, "" before it is loaded (a library's code for one build checks it)
    uint64_t (*frame)(void);                                               // the frame the renderer is recording (it grows by one a frame)
    // Sets the vertex hook (above): 0, or -1 when another library's hook is set. Until one is set the renderer calls nothing per draw
    int (*vertex_hook)(dm_mod_vertex_hook_t fn);
    // The calling thread's viewport request for the draw being recorded: call it from the vertex hook, once for a draw it changes
    dm_mod_vp_adjust_t *(*vp_adjust)(void);
} dm_mod_host_t;

// What a mod library exports (default visibility): the gate numbers it serves, ending with 0, read before anything of the library runs; and its init, called
// once when the host opens it, which checks abi and size, then registers its gates and hooks. A negative return: the library registered nothing
#define DM_MOD_GATES "dm_mod_gates"
#define DM_MOD_INIT "dm_mod_init"
typedef int (*dm_mod_init_t)(const dm_mod_host_t *host);
