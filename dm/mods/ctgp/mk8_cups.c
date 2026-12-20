// PEANUTS: Mario Kart 8 Deluxe 4.0.1: the extra cups a mod adds (its cups table romfs/Peanuts/cups.tsv, written by dev.peanuts.mods.ModPort). The game has 25 cups (12 base, 12
// Booster Course Pass, the battle cup) and 123 track IDs; an extra cup is index 25 to 40, an extra track ID 123 and up, and both live in tables of the host's. The game reaches them
// through the observation gates of its patches.py (dm/games/0100152000022000/patches.py says where and why), each a site of one kind below: the host computes the game's own
// value, or an extra cup's or track's. Without a cups table there are no extra cups, and every gate gives the game's own value. The Booster Course Pass is never touched: its
// cups keep the pass's answer, and an extra cup holds the mod's tracks under their own IDs and folders.
#include "ctgp.h"
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// At most 16 extra cups (25-40), as many as CTGP Deluxe has: the limits in the gates' checks (the rows' generator). The save keeps a cup's Grand Prix rank and trophy as a byte in
// rows of 32 a class (main+0x8670b4 reads +0x588 + class * 0x20 + cup); the extra cups' are the host's (TROPHY_STRIDE): the game took a save with a byte in one of their places
// as damaged and started a new one
enum { BASE_CUPS = 25, BASE_IDS = 123, MAX_CUPS = 16, MAX_TRACKS = 4 * MAX_CUPS, RACE_MAP = 0xc80, ARENA_MAP = 0x1058, REC_TABLE = 96, TROPHY_STRIDE = 0x188, SOUND_ID = 0x494,
       TRACK_ENUM = 0xed765d, NZCV = 768 / 8, GATE_SP = 792 / 8 };
// The site kinds (bits 0-3 of a gate's parameter, then 5 bits per register); the generator of the rows numbers them the same way
enum { K_CTOR, K_CUP, K_MAP_RACE, K_MAP_ARENA, K_NAME, K_PASS, K_CUPLABEL, K_PICT, K_PAGE, K_PAGE2, K_REC, K_LOOP, K_ICON, K_SOUND, K_SNDOBJ, K_PRELOAD };   // 16 at most (4 bits)

typedef struct { char folder[32], pict[40]; uint32_t label; int32_t prefix; int standin; } mk8_track_t;
typedef struct {
    int ncups, ntracks;
    uint32_t cup_label[MAX_CUPS];
    char cup_icon[MAX_CUPS][32];
    char icon_file[2 * MAX_CUPS][64];                            // the race HUD's icon files of the extra cups: UI/cmn/race/ym_CupIcon<icon>_130x130^h.bntx, then _Line^s.bntx
    mk8_track_t track[MAX_TRACKS];
    uint8_t cup[MAX_CUPS][0x80];                                 // the game's cup entry layout: up to 8 tracks of {ID, platform prefix label or -1, name label, flag}
    int32_t race_map[MAX_TRACKS][2], arena_map[MAX_TRACKS][2];   // the game's track -> {cup, place} entries
    char menu_pane[24]; uint32_t menu_label;                     // a text pane of the main menu's layout and the game text it shows (mk8_hud.c); none: ""
} mk8_cups_t;
static mk8_cups_t g;
static uint64_t g_obj;            // the game's course object (cup table at +0, maps at +0xC80 and +0x1058)
static int g_has_pass, g_page;   // the cup select's page: 0 the base cups, 1 the pass's, 2 and up the extra cups, 12 a page
static _Atomic int g_race_id = -1;   // the track of the race being loaded or run (the course sound's set-up, K_SOUND): its music (cups_rom_redirect)
static pthread_once_t g_table_once = PTHREAD_ONCE_INIT;   // the cups table loads once, at the first course object or main menu

static int extra_cup(int64_t c) { return c >= BASE_CUPS && c < BASE_CUPS + g.ncups; }
static int extra_id(int64_t id) { return id >= BASE_IDS && id < BASE_IDS + g.ntracks; }
static int name_ok(const char *s, size_t max) {
    size_t n = strlen(s);
    if (!n || n >= max) return 0;
    for (; *s; s++) if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '_')) return 0;
    return 1;
}
static int number(const char *s, uint32_t *out) { char *e; unsigned long v = strtoul(s, &e, 10); if (!*s || *e || v > 0xffffffffUL) return 0; *out = (uint32_t)v; return 1; }

// A track's enum name -> its ID (the position in main's comma-separated track list minus 1), or -1
static int track_id(const char *list, const char *name) {
    int idx = 0; size_t n = strlen(name);
    for (const char *p = list; *p; idx++) {
        while (*p == ' ') p++;
        const char *e = strchr(p, ','); if (!e) e = p + strlen(p);
        const char *t = e; while (t > p && t[-1] == ' ') t--;
        if ((size_t)(t - p) == n && !memcmp(p, name, n)) return idx - 1;
        p = *e ? e + 1 : e;
    }
    return -1;
}

// Parses a cups table (text) into *c. 0 on success, else a line number (or -1) and nothing is taken; track_list is main's track enum text (NULL: stand-ins become ID 16).
// Rows: "cup <name label> <icon name> <folder 1..4>" in page order, "track <folder> <name label> <prefix label or -> <sound bank track>"
// and at most one "menutext <pane> <label>": the main menu's text pane that shows the game text of that label, in the game's language (who made the port)
int mk8_cups_parse(const char *text, const char *track_list, mk8_cups_t *c) {
    memset(c, 0, sizeof *c);
    char folders[MAX_CUPS][4][32];
    struct { char folder[32]; uint32_t label; int32_t prefix; char bank[32]; } rows[MAX_TRACKS];
    int nrows = 0, line = 0;
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p);
        char buf[512], *f[8]; int nf = 0; line++;
        if (n >= sizeof buf) return line;
        memcpy(buf, p, n); buf[n] = 0; if (n && buf[n - 1] == '\r') buf[n - 1] = 0;
        p = e ? e + 1 : p + n;
        if (!buf[0] || buf[0] == '#') continue;
        for (char *s = buf, *t; nf < 8 && (t = strsep(&s, "\t")); ) f[nf++] = t;
        if (!strcmp(f[0], "cup") && nf == 7) {
            if (c->ncups == MAX_CUPS || !number(f[1], &c->cup_label[c->ncups]) || !name_ok(f[2], sizeof c->cup_icon[0])) return line;
            strcpy(c->cup_icon[c->ncups], f[2]);
            snprintf(c->icon_file[2 * c->ncups], sizeof c->icon_file[0], "UI/cmn/race/ym_CupIcon%s_130x130^h.bntx", f[2]);
            snprintf(c->icon_file[2 * c->ncups + 1], sizeof c->icon_file[0], "UI/cmn/race/ym_CupIcon%s_Line^s.bntx", f[2]);
            for (int k = 0; k < 4; k++) { if (!name_ok(f[3 + k], 32)) return line; strcpy(folders[c->ncups][k], f[3 + k]); }
            c->ncups++;
        } else if (!strcmp(f[0], "track") && nf == 5) {
            if (nrows == MAX_TRACKS || !name_ok(f[1], 32) || !number(f[2], &rows[nrows].label) || !name_ok(f[4], 32)) return line;
            uint32_t pre;
            if (!strcmp(f[3], "-")) rows[nrows].prefix = -1; else if (number(f[3], &pre)) rows[nrows].prefix = (int32_t)pre; else return line;
            strcpy(rows[nrows].folder, f[1]); strcpy(rows[nrows].bank, f[4]); nrows++;
        } else if (!strcmp(f[0], "menutext") && nf == 3) {
            if (c->menu_pane[0] || !name_ok(f[1], sizeof c->menu_pane) || !number(f[2], &c->menu_label)) return line;
            strcpy(c->menu_pane, f[1]);
        } else return line;
    }
    if (!c->ncups) return -1;
    memset(c->race_map, 0xff, sizeof c->race_map); memset(c->arena_map, 0xff, sizeof c->arena_map);
    for (int r = 0; r < c->ncups; r++)
        for (int k = 0; k < 4; k++) {
            int i = 0; while (i < nrows && strcmp(rows[i].folder, folders[r][k])) i++;
            if (i == nrows) return -1;   // a cup's track without its track row
            mk8_track_t *t = &c->track[4 * r + k];
            strcpy(t->folder, rows[i].folder); snprintf(t->pict, sizeof t->pict, "%s_00", rows[i].folder);
            t->label = rows[i].label; t->prefix = rows[i].prefix;
            int sid = track_list ? track_id(track_list, rows[i].bank) : -1;
            t->standin = (sid >= 16 && sid < 64) || (sid >= 75 && sid < BASE_IDS) ? sid : 16;   // a race track with a record (not the seasons or the arenas)
            uint8_t *rec = c->cup[r] + 16 * k; int32_t id = BASE_IDS + 4 * r + k;
            memcpy(rec, &id, 4); memcpy(rec + 4, &t->prefix, 4); memcpy(rec + 8, &t->label, 4); rec[12] = 0;
            c->race_map[4 * r + k][0] = BASE_CUPS + r; c->race_map[4 * r + k][1] = k;
        }
    c->ntracks = 4 * c->ncups;
    return 0;
}

static uint8_t *main_base(void) { return ctgp_main(NULL); }

// The first cups table in the mods' folders (DM_ROMFS_OVERLAY, the first folder wins as for any file)
static void load_table(void) {
    const char *ov = getenv("DM_ROMFS_OVERLAY");
    if (!ov) return;   // the gates are in 4.0.1's main only (its patches.py rows are keyed by its build), so this runs on no other build
    char *roots = strdup(ov), *save = NULL;
    if (!roots) return;
    for (char *root = strtok_r(roots, ":", &save); root; root = strtok_r(NULL, ":", &save)) {
        char path[1024]; snprintf(path, sizeof path, "%s/Peanuts/cups.tsv", root);
        FILE *f = fopen(path, "rb"); if (!f) continue;
        static char text[64 * 1024]; size_t n = fread(text, 1, sizeof text - 1, f); fclose(f); text[n] = 0;
        int bad = n == sizeof text - 1 ? -1 : mk8_cups_parse(text, (const char *)main_base() + TRACK_ENUM, &g);
        if (bad) { memset(&g, 0, sizeof g); LOG("[RED] mk8 cups: %s %s%d: no extra cups", path, bad > 0 ? "line " : "", bad > 0 ? bad : 0); break; }
        g_has_pass = dm_aoc_usable(1);   // add-on 0100152000023001, the Booster Course Pass
        LOG("mk8 cups: %d extra cups (%d tracks from ID %d) from %s; Booster Course Pass %s", g.ncups, g.ntracks, BASE_IDS, path, g_has_pass ? "owned" : "not owned: page 2 shows the extra cups");
        break;
    }
    free(roots);
}

// Track records, 96 a table in each user's save block: time trial records of 0x1a0 bytes (empty: -1 at +0xc; a sead string at +0x80, the ghost's file name, its buffer pointer at
// +0x88) and the ghost list's entries of 0x5c (empty: -1 at +0, main+0x8def38 empties one so). An extra track's entry is the host's, a copy of the table's first empty entry with the
// pointers that pointed into that entry (its string's buffer) moved to the copy. A table with no empty entry gives the stand-in's (the track whose sound bank the extra track uses),
// emptied: never another track's record or ghost name. One block per table base and stride
static pthread_mutex_t g_rec_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { uint64_t base; int64_t stride; uint8_t *mem; uint8_t made[MAX_TRACKS]; } g_rec[32];
static void rec_make(uint8_t *e, uint64_t base, int64_t stride, int k) {
    if (stride == TROPHY_STRIDE) { memset(e, 0, (size_t)stride); return; }   // nothing won yet
    int mark = stride == 0x1a0 ? 0xc : stride == 0x5c ? 0 : -1, sid = g.track[k].standin;
    const uint8_t *t = NULL;
    for (int p = 0; mark >= 0 && p < REC_TABLE && !t; p++) {
        int32_t v; memcpy(&v, (const uint8_t *)(uintptr_t)(base + (uint64_t)p * stride) + mark, 4);
        if (v == -1) t = (const uint8_t *)(uintptr_t)(base + (uint64_t)p * stride);
    }
    int empty = t != NULL;
    if (!t) t = (const uint8_t *)(uintptr_t)(base + (uint64_t)(sid < 75 ? sid - 16 : sid - 27) * stride);
    memcpy(e, t, (size_t)stride);
    for (int64_t o = 0; o + 8 <= stride; o += 8) {
        uint64_t v; memcpy(&v, e + o, 8);
        if (v >= (uintptr_t)t && v < (uintptr_t)t + stride) { v += (uintptr_t)e - (uintptr_t)t; memcpy(e + o, &v, 8); }
    }
    if (!empty && mark >= 0) {
        int32_t none = -1; memcpy(e + mark, &none, 4);
        uint64_t s; memcpy(&s, e + 0x88, 8);
        if (stride == 0x1a0 && s >= (uintptr_t)e && s < (uintptr_t)e + stride) *(char *)(uintptr_t)s = 0;
    }
}
// What an extra track's ghost list entry holds is kept in a file of the player's own save (UserSave); its record is made of that entry as the game makes its own (rec_rebuild).
// hle_fs.c calls cups_save_commit_extra (the hook, through dm/host/hle_mod.c) before a save's working folder becomes the save, so the file is committed with the game's files; it is read back from the save the first time
// an entry is made. An entry is found again by its place in the save object (main+0x8aceb4 returns that object: [[[[main+0x12fb388]]+0x28]+0x190]+0x810; the ghost list
// [[save+0x160]+0x188]) and by its track's folder. Pointers in an entry are kept relative to the entry (its string's buffer) or to main (vtables); tag 0 keeps a word as it is
#define REC_FILE "peanuts_extra_cups.bin"
#define REC_MAGIC "PNXCUPS1"
// An extra cup's Grand Prix stars (a byte at class * 0x20) and trophies (+0x100) are such an entry too, of the cup's first track (kind 2, its offset the user: the save's
// eight user objects at +0xf8, each with its block at +0x188)
enum { SAVE_CHAIN = 0x12fb388, REC_MAX_SAVED = 4096, REC_MAX_STRIDE = 0x200, SAVE_STARS = 0x588, SAVE_USERS = 0xf8, USER_BLOCK = 0x188 };
typedef struct { uint16_t stride; uint8_t origin; uint8_t pad; uint32_t off; char folder[32]; uint8_t data[REC_MAX_STRIDE]; uint8_t tag[REC_MAX_STRIDE / 8]; } rec_saved_t;
static rec_saved_t *g_saved; static int g_nsaved, g_saved_read;
static uint64_t rd64(uint64_t a) { return a && !(a & 7) ? *(const uint64_t *)(uintptr_t)a : 0; }
static uint64_t save_object(void) {
    uint8_t *m = main_base(); if (!m) return 0;
    uint64_t p = rd64(rd64((uint64_t)(uintptr_t)(m + SAVE_CHAIN))); p = rd64(p ? p + 0x28 : 0); p = rd64(p ? p + 0x190 : 0); return rd64(p ? p + 0x810 : 0);
}
static uint64_t (*g_save_object)(void) = save_object;   // the tests give their own
static uint64_t rec_origin(int64_t stride, uint64_t save, uint64_t base, int *kind) {
    if (!save) return 0;
    for (int u = 0; stride == TROPHY_STRIDE && u < 8; u++) { uint64_t o = rd64(save + SAVE_USERS + 8 * (uint64_t)u); if (o && rd64(o + USER_BLOCK) == base) { *kind = 2; return base - (uint64_t)u; } }
    if (stride == 0x5c) { uint64_t l = rd64(save + 0x160); *kind = 1; return rd64(l ? l + 0x188 : 0); }
    return 0;
}
// Where a time trial table the game reads really is. The game also reads a record through an address without the user block's +0x530 (main+0x8a518c has it in its loads; *shift is what
// the base lacks), and the ghost menu (main+0x4a5c48) through copies on its stack, of the user's block (at its sp + 0x13900) and of the staff ghosts' tables (at sp + 0xd0): an
// extra track's entry is the one of the save's own table
enum { TT_TABLE = 0x530, USER_SIZE = 0x16c00, CLASS_SIZE = 0x9c00, MENU_COPY = 0x13900, STAFF_TABLE = 0xb6530, MENU_STAFF = 0xd0 };
static uint64_t g_user_block;   // the block whose table was read last: its 150cc table (the 200cc one is CLASS_SIZE after it)
static uint64_t tt_base(uint64_t base, uint64_t sp, uint64_t *shift) {
    uint64_t save = g_save_object(), o = base - save;
    *shift = 0;
    if (!save) return base;
    if (o < 8ull * USER_SIZE) {
        if (o % USER_SIZE == 0 || o % USER_SIZE == CLASS_SIZE) *shift = TT_TABLE;
        uint64_t c = (o + *shift - TT_TABLE) % USER_SIZE;
        if (c == 0 || c == CLASS_SIZE) g_user_block = base + *shift - c;
        return base + *shift;
    }
    uint64_t c = base - (sp + MENU_COPY), t = base - (sp + MENU_STAFF);
    if (t == 0 || t == CLASS_SIZE) return save + STAFF_TABLE + t;
    return g_user_block && (c == 0 || c == CLASS_SIZE) ? g_user_block + c : base;
}
static void main_range(uint64_t *lo, uint64_t *hi) { uint64_t n; uint8_t *b = ctgp_main(&n); *lo = (uintptr_t)b; *hi = b ? *lo + n : 0; }
static void rec_pack(rec_saved_t *s, const uint8_t *e, int64_t stride) {   // an entry -> its saved form
    uint64_t lo, hi; main_range(&lo, &hi);
    memcpy(s->data, e, (size_t)stride); memset(s->tag, 0, sizeof s->tag);
    for (int64_t o = 0; o + 8 <= stride; o += 8) {
        uint64_t v; memcpy(&v, e + o, 8);
        if (v >= (uintptr_t)e && v < (uintptr_t)e + stride) { v -= (uintptr_t)e; s->tag[o / 8] = 1; }
        else if (lo && v >= lo && v < hi) { v -= lo; s->tag[o / 8] = 2; }
        memcpy(s->data + o, &v, 8);
    }
}
static void rec_unpack(uint8_t *e, const rec_saved_t *s, int64_t stride) {
    uint64_t lo, hi; main_range(&lo, &hi);
    memcpy(e, s->data, (size_t)stride);
    for (int64_t o = 0; o + 8 <= stride; o += 8) {
        uint64_t v; memcpy(&v, e + o, 8);
        if (s->tag[o / 8] == 1) v += (uintptr_t)e; else if (s->tag[o / 8] == 2) v += lo;
        memcpy(e + o, &v, 8);
    }
}
// The save's file, read once (the committed save: DM_SAVE; a damaged file is left out whole, red)
static void rec_read_saved(void) {
    if (g_saved_read) return;
    g_saved_read = 1;
    if (!(g_saved = calloc(REC_MAX_SAVED, sizeof *g_saved))) return;
    const char *d = getenv("DM_SAVE"); char path[1100]; if (!d) return;
    snprintf(path, sizeof path, "%s/%s", d, REC_FILE);
    FILE *f = fopen(path, "rb"); if (!f) return;
    char magic[8]; uint32_t n = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, REC_MAGIC, 8) || fread(&n, 4, 1, f) != 1 || n > REC_MAX_SAVED) { LOG("[RED] mk8 cups: %s is not a records file: left out", path); fclose(f); return; }
    for (uint32_t i = 0; i < n; i++) {
        rec_saved_t *s = &g_saved[i];
        if (fread(s, offsetof(rec_saved_t, data), 1, f) != 1 || !s->stride || s->stride > REC_MAX_STRIDE || fread(s->data, s->stride, 1, f) != 1 || fread(s->tag, (s->stride + 7) / 8, 1, f) != 1) {
            LOG("[RED] mk8 cups: %s is cut short at entry %u: left out", path, i); g_nsaved = 0; fclose(f); return;
        }
        s->folder[31] = 0;
    }
    g_nsaved = (int)n; fclose(f);
    LOG("mk8 cups: %d extra track records from %s", g_nsaved, path);
}
static rec_saved_t *rec_find(int64_t stride, int kind, uint64_t off, const char *folder) {
    for (int i = 0; i < g_nsaved; i++) if (g_saved[i].stride == stride && g_saved[i].origin == kind && g_saved[i].off == off && !strcmp(g_saved[i].folder, folder)) return &g_saved[i];
    return NULL;
}
// Whether a saved ghost's file (sg or fg, the position's number) is there; the game drops its own entries without one at boot (main+0x8a3fd0)
static int ghost_there(const rec_saved_t *s) {
    const char *d = getenv("DM_SAVE"); char path[1100]; int32_t n; memcpy(&n, s->data, 4);
    if (!d || n < 0) return 1;
    snprintf(path, sizeof path, "%s/%cg%02d.dat", d, s->off ? 'f' : 's', n);
    return !access(path, F_OK);
}
static uint64_t rec_entry(uint64_t base, int64_t stride, int k) {
    pthread_mutex_lock(&g_rec_lock);
    int b = 0; while (b < 32 && g_rec[b].mem && !(g_rec[b].base == base && g_rec[b].stride == stride)) b++;
    uint64_t out = 0;
    if (b < 32) {
        if (!g_rec[b].mem && (g_rec[b].mem = calloc(MAX_TRACKS, (size_t)stride))) {
            g_rec[b].base = base; g_rec[b].stride = stride;
            LOG("mk8 cups: track records at %#llx (stride %#llx): extra tracks' entries in the host's table %d", (unsigned long long)base, (unsigned long long)stride, b);
        }
        if (g_rec[b].mem) {
            uint8_t *e = g_rec[b].mem + (size_t)k * stride;
            if (!g_rec[b].made[k]) {
                int kind = -1; uint64_t o = rec_origin(stride, g_save_object(), base, &kind);
                rec_read_saved();
                const rec_saved_t *s = o && base >= o ? rec_find(stride, kind, base - o, g.track[k].folder) : NULL;
                if (s && (stride != 0x5c || ghost_there(s))) rec_unpack(e, s, stride); else rec_make(e, base, stride, k);
                g_rec[b].made[k] = 1;
            }
            out = (uint64_t)(uintptr_t)e;
        }
    }
    pthread_mutex_unlock(&g_rec_lock);
    return out;
}
// The game keeps no record of its own: it empties a user's record tables (main+0x8ddab0) and fills them from the ghost list, 96 entries a class (main+0x8ddd34), after the save is read
// and after each change of the list. Both go on over the extra tracks here. rec_reset: what main+0x86ec70 writes into an entry, for the extra tracks' of a user's two tables
static void rec_reset(uint64_t table) {
    pthread_mutex_lock(&g_rec_lock);
    for (int b = 0; b < 32 && g_rec[b].mem; b++)
        for (int k = 0; g_rec[b].stride == 0x1a0 && (g_rec[b].base == table || g_rec[b].base == table + CLASS_SIZE) && k < g.ntracks; k++) {
            static const int32_t empty[7] = { -1, -1, -1, -1, 0, 4, 2 };
            if (g_rec[b].made[k]) memcpy(g_rec[b].mem + (size_t)k * 0x1a0, empty, sizeof empty);
        }
    pthread_mutex_unlock(&g_rec_lock);
}
// The end of the fill's loop, before its add x26, x26, #0x5c (x25 the next record + 0x198, x26 this list entry + 0x2c, x24 the entries left): after the game's last, a pass for each
// extra track with a ghost
static void rec_rebuild(uint64_t *regs) {
    static __thread int next; static __thread uint64_t table, list;
    if (regs[24]) return;
    pthread_once(&g_table_once, load_table);   // the first fill comes before the first course object
    if (!next) { table = regs[25] - 0x198 - CLASS_SIZE; list = regs[26] - 0x2c - (REC_TABLE - 1) * 0x5c; }
    while (next < g.ntracks) {
        int k = next++;
        uint64_t l = rec_entry(list, 0x5c, k), e;
        if (!l || *(const int32_t *)(uintptr_t)l < 0 || !(e = rec_entry(table, 0x1a0, k))) continue;
        regs[24] = 1; regs[25] = e + 0x198; regs[26] = l + 0x2c - 0x5c;
        return;
    }
    next = 0;
}
// The save block a cup's trophies are read from and written to (at + 0x588 and + 0x688 + class * 0x20 + cup): an extra cup's are the host's entry, placed so that this hits it
uint64_t mk8_cups_trophy_block(uint64_t block, int cup) {
    static uint8_t none[TROPHY_STRIDE];   // no room for an entry: what is won is not kept
    if (!extra_cup(cup)) return block;
    uint64_t e = rec_entry(block, TROPHY_STRIDE, 4 * (cup - BASE_CUPS));
    if (!e) { memset(none, 0, sizeof none); e = (uint64_t)(uintptr_t)none; }
    return e - SAVE_STARS - (uint64_t)cup;
}
// Hidden from the game (hle_fs.c's directory lists): at boot it deletes the files of its save it does not know (main+0x8a3fd0) and commits that. The records file, and the extra tracks'
// ghosts: sg or fg and their position's three digits, of which the game reads two. They are committed with the records file, which no other game's save has
static int cups_save_hidden(const char *f) {
    if (!strcmp(f, REC_FILE)) return 1;
    if (strlen(f) != 9 || (f[0] != 's' && f[0] != 'f') || f[1] != 'g' || strcmp(f + 5, ".dat")) return 0;
    for (int i = 2; i < 5; i++) if (f[i] < '0' || f[i] > '9') return 0;
    const char *d = getenv("DM_SAVE"); char path[1100];
    snprintf(path, sizeof path, "%s/%s", d ? d : "", REC_FILE);
    return d && !access(path, F_OK);
}
// Before UserSave's commit: the save's records file again, the entries made in this run in their saved form and the others as read
static void cups_save_commit_extra(const char *name, const char *work_dir) {
    if (!g.ntracks || strcmp(name, "UserSave")) return;
    uint64_t save = g_save_object();
    pthread_mutex_lock(&g_rec_lock);
    rec_read_saved();
    int changed = 0;
    for (int b = 0; b < 32 && g_rec[b].mem && g_saved; b++) {
        int kind = -1; uint64_t o = rec_origin(g_rec[b].stride, save, g_rec[b].base, &kind);
        if (!o || g_rec[b].base < o || g_rec[b].stride > REC_MAX_STRIDE) continue;
        for (int k = 0; k < g.ntracks; k++) {
            if (!g_rec[b].made[k]) continue;
            rec_saved_t *s = rec_find(g_rec[b].stride, kind, g_rec[b].base - o, g.track[k].folder);
            if (!s && g_rec[b].stride == 0x5c && *(const int32_t *)(void *)(g_rec[b].mem + (size_t)k * 0x5c) < 0) continue;   // no ghost, and none before
            if (!s && g_nsaved < REC_MAX_SAVED) s = &g_saved[g_nsaved++];
            if (!s) continue;
            s->stride = (uint16_t)g_rec[b].stride; s->origin = (uint8_t)kind; s->off = (uint32_t)(g_rec[b].base - o);
            snprintf(s->folder, sizeof s->folder, "%s", g.track[k].folder);
            rec_pack(s, g_rec[b].mem + (size_t)k * g_rec[b].stride, g_rec[b].stride); changed = 1;
        }
    }
    if (changed) {
        char path[1100], tmp[1110]; snprintf(path, sizeof path, "%s/%s", work_dir, REC_FILE); snprintf(tmp, sizeof tmp, "%s.tmp", path);
        FILE *f = fopen(tmp, "wb"); uint32_t n = (uint32_t)g_nsaved; int ok = f && fwrite(REC_MAGIC, 1, 8, f) == 8 && fwrite(&n, 4, 1, f) == 1;
        for (int i = 0; ok && i < g_nsaved; i++)
            ok = fwrite(&g_saved[i], offsetof(rec_saved_t, data), 1, f) == 1 && fwrite(g_saved[i].data, g_saved[i].stride, 1, f) == 1 && fwrite(g_saved[i].tag, (g_saved[i].stride + 7) / 8, 1, f) == 1;
        if (f && fclose(f)) ok = 0;
        if (!ok || rename(tmp, path)) { LOG("[RED] mk8 cups: could not write %s (%s): the extra tracks' records of this run are not saved", path, strerror(errno)); remove(tmp); }
    }
    pthread_mutex_unlock(&g_rec_lock);
}

static void set_cmp(uint64_t *regs, uint32_t a, uint32_t b) {   // the flags of cmp wA, wB
    uint32_t r = a - b;
    regs[NZCV] = (uint64_t)((r >> 31) << 31 | (uint32_t)(r == 0) << 30 | (uint32_t)(a >= b) << 29 | (((a ^ b) & (a ^ r)) >> 31) << 28);
}

// The sound parameters' row of a track (mk8_hud.c, the music's rows): an extra track's is its sound bank track's (the game has none for it, and its default
// row has no music: the race was silent); any other track's is its own
int mk8_cups_trophy_cup(int cup) { return extra_cup(cup) ? cup - BASE_CUPS : cup; }   // the cup whose trophy pictures a cup's shows: an extra cup has none of its own
int mk8_cups_sound_row(int id) { return extra_id(id) ? g.track[id - BASE_IDS].standin : id; }

// The race music's second version (CTGP Deluxe's B: some of its tracks have pBGM_<name>_B_N / _B_F beside their own), switched live in a race (mk8_hud.c
// restarts the music). While switched, an extra track's streams are the version chosen. It resets at each race's course sound set-up (K_SOUND)
static _Atomic int g_music_b;

// "Audio/Resource/Stream/pBGM_<name>_N.bfstm" (or _F, the last lap): 1 with the name's span and the kind; anything else 0
static int course_stream(const char *p, const char **name, size_t *len, char *kind) {
    const char *dir = "Audio/Resource/Stream/pBGM_";
    size_t dl = strlen(dir), n = strlen(p);
    if (strncmp(p, dir, dl) || n < dl + 9 || strcmp(p + n - 6, ".bfstm") || p[n - 8] != '_' || (p[n - 7] != 'N' && p[n - 7] != 'F')) return 0;
    *name = p + dl; *len = n - dl - 8; *kind = p[n - 7];
    return *len < 32;
}

// A file of the mods' folders (DM_ROMFS_OVERLAY), as hle_fs.c would find it
static int overlay_has(const char *rel) {
    const char *ov = getenv("DM_ROMFS_OVERLAY");
    char *roots = ov ? strdup(ov) : NULL, *save = NULL; int found = 0;
    for (char *root = roots ? strtok_r(roots, ":", &save) : NULL; root && !found; root = strtok_r(NULL, ":", &save)) {
        char path[1024]; snprintf(path, sizeof path, "%s/%s", root, rel); found = !access(path, F_OK);
    }
    free(roots);
    return found;
}

// The music manager plays `playing` (a music name, pBGM_<name>_N or _F): switch the race's music to its other version when the race's extra track has a B. 1 when switched
// (the caller restarts the music); 0 when the race's music has no second version (or this is no course music), and nothing changes
int mk8_cups_music_switch(const char *playing) {
    char path[128]; const char *name; size_t len; char kind;
    snprintf(path, sizeof path, "Audio/Resource/Stream/%.60s.bfstm", playing ? playing : "");
    if (!playing || !course_stream(path, &name, &len, &kind)) return 0;
    int id = g_race_id;
    if (!extra_id(id)) return 0;
    const char *home = g.track[id - BASE_IDS].folder;
    char b[96]; snprintf(b, sizeof b, "Audio/Resource/Stream/pBGM_%s_B_N.bfstm", home);
    if (!overlay_has(b)) return 0;
    int now = !g_music_b; g_music_b = now;
    LOG("mk8 cups: the race music of %s switched to its version %c", home, now ? 'B' : 'A');
    return 1;
}

// The songs' titles and composers (the port's romfs/Peanuts/songs.tsv: language folder, stream name, version A or B, N or F, title, composer), in the game's
// language: the one whose UI/<folder>/message.sarc the game opens. Read at the first race (K_SOUND)
enum { SONG_MAX = 64 };
typedef struct { char home[32], set, kind; uint16_t title[SONG_MAX], author[SONG_MAX]; } song_t;
static song_t *g_songs; static int g_nsongs;
static char g_lang[8];
static _Atomic unsigned g_race_serial;   // counts the races (K_SOUND)

static void utf16(uint16_t *out, const char *s) {
    int n = 0;
    while (*s && n < SONG_MAX - 2) {
        const unsigned char *p = (const unsigned char *)s; uint32_t c; int len = *p < 0x80 ? 1 : *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
        c = len == 1 ? *p : *p & (0xff >> (len + 1));
        for (int i = 1; i < len; i++) { if ((p[i] & 0xc0) != 0x80) { out[n] = 0; return; } c = c << 6 | (p[i] & 0x3f); }
        if (c < 0x10000) out[n++] = (uint16_t)c; else { c -= 0x10000; out[n++] = (uint16_t)(0xd800 | c >> 10); out[n++] = (uint16_t)(0xdc00 | (c & 0x3ff)); }
        s += len;
    }
    out[n] = 0;
}

static void load_songs(void) {
    const char *ov = getenv("DM_ROMFS_OVERLAY");
    if (g_songs || !g_lang[0] || !ov) return;
    char *roots = strdup(ov), *save = NULL;
    for (char *root = roots ? strtok_r(roots, ":", &save) : NULL; root; root = strtok_r(NULL, ":", &save)) {
        char line[1024]; snprintf(line, sizeof line, "%s/Peanuts/songs.tsv", root);
        FILE *f = fopen(line, "rb"); if (!f) continue;
        int cap = 0, bad = 0;
        while (fgets(line, sizeof line, f)) {
            char *s = line, *c[6] = {0}; int n = 0;
            line[strcspn(line, "\r\n")] = 0;
            for (char *t; n < 6 && (t = strsep(&s, "\t")); ) c[n++] = t;
            if (n != 6 || s || !name_ok(c[1], 32) || strlen(c[2]) != 1 || strlen(c[3]) != 1) { bad++; continue; }
            if (strcmp(c[0], g_lang)) continue;
            if (g_nsongs == cap) {
                song_t *m = realloc(g_songs, (size_t)(cap = cap ? 2 * cap : 128) * sizeof *m);
                if (!m) break;
                g_songs = m;
            }
            song_t *e = &g_songs[g_nsongs++];
            snprintf(e->home, sizeof e->home, "%s", c[1]); e->set = c[2][0]; e->kind = c[3][0]; utf16(e->title, c[4]); utf16(e->author, c[5]);
        }
        fclose(f);
        LOG("%smk8 cups: %d songs of the mod in %s%s", bad ? "[RED] " : "", g_nsongs, g_lang, bad ? " (rows that are none left out)" : "");
        break;
    }
    free(roots);
}

unsigned mk8_cups_race_serial(void) { return g_race_serial; }
int mk8_cups_music_version(void) { return g_music_b; }

// The title and composer of the race music `playing` (pBGM_<name>_N or _F) in its version: 1 when the mod has them. own: only a last lap's (_F) song of its own
int mk8_cups_song(const char *playing, int own, uint16_t title[SONG_MAX], uint16_t author[SONG_MAX]) {
    char path[128]; const char *name; size_t len; char kind;
    snprintf(path, sizeof path, "Audio/Resource/Stream/%.60s.bfstm", playing ? playing : "");
    if (!playing || !course_stream(path, &name, &len, &kind)) return 0;
    int id = g_race_id, b = g_music_b;
    if (!extra_id(id)) return 0;
    const char *home = g.track[id - BASE_IDS].folder;
    const song_t *best = NULL;
    for (int i = 0; i < g_nsongs; i++) {
        const song_t *e = &g_songs[i];
        if (strcmp(e->home, home) || e->set != (b ? 'B' : 'A')) continue;
        if (e->kind == kind) { best = e; break; }
        if (e->kind == 'N' && !own) best = e;
    }
    if (!best || (own && best->kind != kind)) return 0;
    memcpy(title, best->title, sizeof best->title); memcpy(author, best->author, sizeof best->author);
    return 1;
}

// A race's music (hle_fs.c asks before it looks a RomFS path up in the mods' folders). The game picks a track's music by the track's row of its sound
// parameters (Audio/Bin/slink2.bslnk, main+0x7f560), which has no row for an extra track (its default row has none: the race was silent; mk8_cups_sound_row gives it its bank track's). While an extra
// track is raced, a course stream (Audio/Resource/Stream/pBGM_<name>_N.bfstm, or _F for the last lap) is the extra track's own of the same kind,
// pBGM_<folder>_N / _F (the port keeps CTGP's under the track's folder name), or after a switch (mk8_cups_music_switch) its second, pBGM_<folder>_B_N / _B_F.
// hle_fs.c serves it only when a mod folder has it. NULL: the path as asked
static const char *cups_rom_redirect(const char *rest) {
    static __thread char alt[256];
    const char *p = rest, *name; size_t len; char kind;
    while (*p == '/') p++;
    if (!g_lang[0] && !strncmp(p, "UI/", 3) && strlen(p) == strlen("UI/EUen/message.sarc") && !strcmp(p + 7, "/message.sarc")) { char lang[8]; snprintf(lang, sizeof lang, "%.4s", p + 3); if (name_ok(lang, 8)) memcpy(g_lang, lang, sizeof lang); }   // the game's language
    if (!course_stream(p, &name, &len, &kind)) return NULL;
    int id = g_race_id, b = g_music_b;
    if (!extra_id(id)) return NULL;
    const char *home = g.track[id - BASE_IDS].folder;
    snprintf(alt, sizeof alt, "%.*spBGM_%s%s_%c.bfstm", (int)(name - rest - 5), rest, home, b ? "_B" : "", kind);
    static _Atomic uint32_t logged;   // once a stream of a race: the hash of the last one logged
    uint32_t h = 2166136261u; for (const char *q = alt; *q; q++) h = (h ^ (uint8_t)*q) * 16777619u;
    if (logged != h) { logged = h; LOG("mk8 cups: %s of %s's race is %s (when a mod has it)", p, home, alt); }
    return alt;
}

// The main menu's text pane and its label (mk8_hud.c): 1 when the cups table has one. The menu can come before the first course object, so the table loads here too
int mk8_cups_menu_text(const char **pane, uint32_t *label) {
    pthread_once(&g_table_once, load_table);
    if (!g.menu_pane[0]) return 0;
    *pane = g.menu_pane; *label = g.menu_label;
    return 1;
}

// The extra cups' pages are there, but not in local wireless play with a console that may lack the mod: it has no track 123. Local wireless is on as hle_coop.c
// node_make reads DM_COOP (unset, empty, "off" and "0" are off). Since 0.2.0 every plain start of this game has it on (Peanuts Local's ready start, DM_COOP=auto),
// which hid the extra cups in every start (GitHub issue #2546). Such a start carries its mods value (DM_COOP_MODS, read as hle_coop.c c_mods reads it), and the
// co-op module lets in only a console with the same value, which covers the cups table and every track file: with a value that is not zero the pages stay. Zero
// is also the value of a console with no mods at all, which may then join (a DM_COOP line typed by hand, without the launcher's value): they go as before
static int pages(void) {
    if (!g.ncups) return 0;
    const char *c = getenv("DM_COOP");
    if (!c || !*c || !strcmp(c, "off") || !strcmp(c, "0")) return 1;
    const char *m = getenv("DM_COOP_MODS");
    return m && strlen(m) == 16 && strspn(m, "0123456789abcdefABCDEF") == 16 && strtoull(m, NULL, 16) != 0;
}
// The page after (d 1) or before (d -1) page p, around: without the pass there is none of its cups
static int page_step(int p, int d) {
    int n = 2 + (g.ncups + 11) / 12;
    do p = (p + d + n) % n; while (p == 1 && !g_has_pass);
    return p;
}

// The end of the cup select's update (x19 its screen), every frame: ldr x8, [x19, #0x1b0] (its buttons' manager); ldr w8, [x8, #0x30] (the cursor's button); str w8, [x19, #0x5a8].
// after: those three. Before them, for a blr x8: where the cursor stands on a button without a cup (a page turned to the last one, which has empty places), the manager's cursor
// setter (main+0x8af3f4: player, button, 0, 1, 0) for a cup of that page; else a function that returns at once
static void page_cursor(uint64_t *regs, int after) {
    uint64_t scr = regs[19], mgr = rd64(scr + 0x1b0), b = 0;
    uint32_t at = *(const uint32_t *)(uintptr_t)(mgr + 0x30);
    if (after) { *(uint32_t *)(uintptr_t)(scr + 0x5a8) = at; regs[8] = at; return; }
    int n = g.ncups - (g_page - 2) * 12;
    if (at < 12) b = rd64(scr + 0x4c0 + 8 * at);
    int move = pages() && g_page >= 2 && n > 0 && b && *(const int32_t *)(uintptr_t)(b + 0x3d0) == -1 && *(const uint32_t *)(uintptr_t)(scr + 0x124) == 1 &&   // the second page, at rest
               *(const uint32_t *)(uintptr_t)(scr + 0x1a8) >> 31;
    regs[8] = (uint64_t)(uintptr_t)main_base() + (move ? 0x8af3f4 : 0x8ade84);
    if (!move) return;
    regs[0] = mgr; regs[1] = 0; regs[2] = (int)(at % 6) < n ? at % 6 : (uint32_t)n - 1; regs[3] = 0; regs[4] = 1; regs[5] = 0;
}

// A register of the guest's at a gate: the rewriter keeps its x18 in the thread's slot (the frame's is the host's)
static uint64_t greg(const uint64_t *regs, int n) { return n == 18 ? (uint64_t)(uintptr_t)dm_slot_get(18) : regs[n]; }

static void cups_gate(uint64_t *regs, int param) {
    int kind = param & 15, r0 = param >> 4 & 31, r1 = param >> 9 & 31, r2 = param >> 14 & 31, r3 = param >> 19 & 31;
    switch (kind) {
    case K_CTOR:   // x0 = the course object; its constructor runs once, at the first menu
        g_obj = regs[0];
        pthread_once(&g_table_once, load_table);
        return;
    case K_CUP: {   // add xD, xB, xI, lsl #7: the cup entry (an index the game's check let through only for the extra cups; any other out of range reads entry 0, as before)
        int64_t i = (int64_t)regs[r2];
        if (extra_cup(i) && regs[r1] == g_obj) { regs[r0] = (uint64_t)(uintptr_t)g.cup[i - BASE_CUPS]; return; }
        regs[r0] = regs[r1] + (uint64_t)(i < BASE_CUPS ? i : 0) * 0x80;
        return;
    }
    case K_MAP_RACE: case K_MAP_ARENA: {   // add xD, xB, xI, lsl #3, read at +0xC80 / +0x1058: the track's map entry
        int64_t i = (int64_t)regs[r2];
        if (extra_id(i) && regs[r1] == g_obj) {
            regs[r0] = kind == K_MAP_RACE ? (uint64_t)(uintptr_t)g.race_map[i - BASE_IDS] - RACE_MAP : (uint64_t)(uintptr_t)g.arena_map[i - BASE_IDS] - ARENA_MAP;
            return;
        }
        regs[r0] = regs[r1] + (uint64_t)(i < BASE_IDS ? i : 0) * 8;
        return;
    }
    case K_NAME: {   // an enum's name for index w19 above the game's last, where the game's answer is null. r0 0: the track enum (ID + 1 above 123), an extra track's folder;
        // r0 1: the cup enum (cup + 1 above 24, read for the Grand Prix's play report, "Cup"), an extra cup's icon name
        int64_t i = (int32_t)regs[19] - 1;
        regs[0] = r0 == 0 ? (extra_id(i) ? (uint64_t)(uintptr_t)g.track[i - BASE_IDS].folder : 0) : (extra_cup(i) ? (uint64_t)(uintptr_t)g.cup_icon[i - BASE_CUPS] : 0);
        return;
    }
    case K_PASS: {   // the pass check's "none" (3) for cups beyond 23: an extra cup is there (0)
        int32_t cup = *(const int32_t *)(uintptr_t)regs[1];
        regs[9] = extra_cup(cup) ? 0 : 3;
        return;
    }
    case K_CUPLABEL: {   // ldr w0, [x8, x9, lsl #2]: the cup's name label
        int64_t i = (int64_t)regs[9];
        regs[0] = extra_cup(i) ? g.cup_label[i - BASE_CUPS] : *(const uint32_t *)(uintptr_t)(regs[8] + (uint64_t)i * 4);
        return;
    }
    case K_PICT: {   // ldr x20, [x8]: the course picture name of track [x21]
        int32_t id = *(const int32_t *)(uintptr_t)regs[21];
        regs[20] = extra_id(id) ? (uint64_t)(uintptr_t)g.track[id - BASE_IDS].pict : *(const uint64_t *)(uintptr_t)regs[8];
        return;
    }
    case K_PAGE:   // the cup select's pages (x19 its screen). The game has two, the base cups and the pass's, and a state for each; the extra cups' are further ones of the second
        if (r0 >= 4) { page_cursor(regs, r0 == 5); return; }
        if (!pages()) { if (r0 == 2) regs[1] = 5; return; }
        switch (r0) {
        case 0: case 1:   // the page turns with the buttons in w20 (bit 11 L, else R or the cursor), from the first page (0) or from another (1)
            g_page = page_step(r0 ? g_page : 0, regs[20] & 1u << 11 ? -1 : 1);
            return;
        case 2:   // mov w1, #5 (the state that turns back to the first page): 3, the one that turns to the second, when another page of its comes; then the screen's page byte
            // (+0x5a3, cleared before) is that of the second again
            regs[1] = g_page ? 3 : 5;
            if (g_page) *(uint8_t *)(uintptr_t)(regs[19] + 0x5a3) = 1;
            return;
        case 3: {   // the screen looks for the cup at [sp + 8], which is not on the page it shows: w8 12 makes it fill the first page, anything else the second
            int32_t cup = *(const int32_t *)(uintptr_t)(regs[GATE_SP] + 16 + 8);
            g_page = extra_cup(cup) ? 2 + (cup - BASE_CUPS) / 12 : cup >= 12 && cup < 24 && g_has_pass;
            regs[8] = g_page ? 0 : 12;
            return;
        }
        }
        return;
    case K_PAGE2:   // the cup of a button. r0 1: str w24, the first page's are filled (its own cups). 0: str w25, the second's (12 to 23): an extra cup's, or none (-1) past the last.
        // A button without a cup is not shown, its cursor is: 2: the name of the pane the button keeps (its icon with the cursor, N_CupIcon_00) when it is made, 3: mov w1, #1, that
        // pane shown for the cup at [x20]
        if (r0 == 1) { g_page = 0; return; }
        if (r0 == 2) { regs[8] = (uint64_t)(uintptr_t)"N_Btn_00"; return; }
        if (r0 == 3) { regs[1] = *(const int32_t *)(uintptr_t)regs[20] != -1; return; }
        if (r0 == 4) { if ((int32_t)regs[8] < 0) regs[8] = 0; return; }   // 4 to 6 are the records': no kind is left
        if (r0 == 5) { rec_reset(regs[19]); return; }
        if (r0 == 6) { rec_rebuild(regs); return; }
        if (pages() && g_page >= 2) { int k = (g_page - 2) * 12 + (int32_t)regs[25] - 12; regs[25] = (uint32_t)(k < g.ncups ? BASE_CUPS + k : -1); }
        return;
    case K_REC: {   // madd xA, xP, xS, xB (a record's address: position, stride, table): position 96 and up is an extra track's (ID 123 + k takes position 107 + k)
        int64_t pos = (int32_t)greg(regs, r1), stride = (int32_t)greg(regs, r2); uint64_t at = greg(regs, r3);
        if (pos >= REC_TABLE && extra_id(pos + 16) && stride > 0 && stride <= 0x10000) {
            uint64_t shift = 0, base = stride == 0x1a0 ? tt_base(at, regs[GATE_SP] + 16, &shift) : at;
            uint64_t e = rec_entry(base, stride, (int)(pos + 16 - BASE_IDS));
            if (e) { regs[r0] = e - shift; return; }
        }
        regs[r0] = at + (uint64_t)(pos * stride);
        return;
    }
    case K_LOOP:   // cmp wN, #123 closing a loop over track IDs: the extra tracks too
        set_cmp(regs, (uint32_t)regs[r0], BASE_IDS + g.ntracks);
        return;
    case K_ICON: {   // ldr x2, [x8, x9, lsl #3]: the cup icon's name (race intro, Mario Kart TV) for the cup the game capped at 23, kept at [base + offset]:
        // base register r0 (31: the game's sp), offset r1 | r2 << 5 (signed, 10 bits)
        int32_t off = (int32_t)((uint32_t)(r1 | r2 << 5) << 22) >> 22;
        int32_t cup = *(const int32_t *)(uintptr_t)((r0 == 31 ? regs[GATE_SP] + 16 : regs[r0]) + (uint64_t)(int64_t)off);
        regs[2] = extra_cup(cup) ? (uint64_t)(uintptr_t)g.cup_icon[cup - BASE_CUPS] : *(const uint64_t *)(uintptr_t)(regs[8] + regs[9] * 8);
        return;
    }
    case K_PRELOAD: {   // a nop in the loop the cuts made of the last call of the race HUD's icon preload (main+0x50c6a8, also Mario Kart TV's): each pass loads the next
        // file, first the game's own last one (x8 as the game set it), then the extra cups' icons, which the race intro and Mario Kart TV only find when loaded here. The
        // arguments go where the game's call had them: x0 = x19, x1 = sp holding {x20, path} (a sead::SafeString). Z set: none left, the loop ends
        static int next;
        const char *p = next == 0 ? (const char *)(uintptr_t)regs[8] : next - 1 < 2 * g.ncups ? g.icon_file[next - 1] : NULL;
        if (!p) { next = 0; regs[NZCV] = 1u << 30; return; }
        next++;
        uint8_t *sp = (uint8_t *)(uintptr_t)(regs[GATE_SP] + 16);
        uint64_t s = (uint64_t)(uintptr_t)p; memcpy(sp, &regs[20], 8); memcpy(sp + 8, &s, 8);
        regs[0] = regs[19]; regs[1] = (uint64_t)(uintptr_t)sp; regs[NZCV] = 0;
        return;
    }
    case K_SOUND: {   // ldr wD, [xB, #0x494]: the course sound's track ID, read for its per-track sound rows; an extra track reads its sound bank track's (its bank is a copy of that track's)
        int32_t id = *(const int32_t *)(uintptr_t)(regs[r1] + SOUND_ID);
        regs[r0] = (uint32_t)(extra_id(id) ? g.track[id - BASE_IDS].standin : id);
        g_music_b = 0; g_race_serial++;   // a race starts with its music's first version
        load_songs();
        g_race_id = id;
        return;
    }
    case K_SNDOBJ: {   // str x0, [x19, #0x1e0]: the sound object of the row at +0x1d8. An extra track whose bank lacks the row's sound gets none: drop the row too, as main+0x93114 checks it
        uint8_t *o = (uint8_t *)(uintptr_t)regs[19];
        memcpy(o + 0x1e0, &regs[0], 8);
        if (!regs[0] && extra_id(*(const int32_t *)(o + SOUND_ID))) memset(o + 0x1d8, 0, 8);
        return;
    }
    }
}

// The host's side (mod_ctgp.c's init): the gate, and the three hooks, which the host asks only while this library is open
void mk8_cups_attach(void) {
    static const dm_mod_hooks_t hooks = {.rom_redirect = cups_rom_redirect, .save_commit_extra = cups_save_commit_extra, .save_hidden = cups_save_hidden};
    ctgp_host->gate("OBS_MK8_CUPS", OBS_MK8_CUPS, cups_gate);
    ctgp_host->hooks(&hooks);
}
