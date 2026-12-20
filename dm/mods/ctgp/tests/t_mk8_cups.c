// PEANUTS: Mario Kart 8 Deluxe 4.0.1's extra cups (dm/mods/ctgp/mk8_cups.c): the cups table a mod port writes, and every gate kind against a synthetic course object, record table
// and register frame. Without a table every gate must give the game's own value.
#include "t_host.h"
#include "../mk8_cups.c"
#include <assert.h>
#include <unistd.h>
#include <sys/stat.h>


static int P(int kind, int a, int b, int c, int d) { return kind | a << 4 | b << 9 | c << 14 | d << 19; }   // a gate's parameter, as the rows' generator writes it
static const char *LIST = "Invalid , Gu_Menu , Test , R01, R02, R03, R04, R05, R06, R07, R08, R09, R10, R11, R12, R13, R14, Gu_MarioCircuit , Gu_DossunIseki";   // IDs -1.. 17
static const char *TABLE =
    "# a port's cups table\n"
    "cup\t12301\tBoo\tCT_30\tCT_31\tCT_32\tCT_33\n"
    "cup\t12302\tCoin\tCT_34\tCT_35\tCT_36\tCT_37\r\n"
    "track\tCT_30\t12401\t-\tGu_DossunIseki\n"
    "track\tCT_31\t12402\t1461\tGu_MarioCircuit\n"
    "track\tCT_32\t12403\t-\tNoSuchTrack\n"
    "track\tCT_33\t12404\t-\tGu_DossunIseki\n"
    "track\tCT_34\t12405\t-\tGu_DossunIseki\n"
    "track\tCT_35\t12406\t-\tGu_DossunIseki\n"
    "track\tCT_36\t12407\t-\tGu_DossunIseki\n"
    "track\tCT_37\t12408\t-\tGu_DossunIseki\n";

static void test_parse(void) {
    mk8_cups_t c;
    assert(mk8_cups_parse(TABLE, LIST, &c) == 0);
    assert(c.ncups == 2 && c.ntracks == 8);
    assert(c.cup_label[1] == 12302 && !strcmp(c.cup_icon[0], "Boo") && !strcmp(c.cup_icon[1], "Coin"));
    assert(!strcmp(c.track[0].folder, "CT_30") && !strcmp(c.track[0].pict, "CT_30_00") && c.track[1].label == 12402 && c.track[1].prefix == 1461 && c.track[0].prefix == -1);
    assert(c.track[0].standin == 17 && c.track[1].standin == 16 && c.track[2].standin == 16);   // a bank track that is no race track stands in as ID 16
    int32_t e[4]; memcpy(e, c.cup[1] + 16 * 2, 16);
    assert(e[0] == 123 + 6 && e[1] == -1 && e[2] == 12407 && c.cup[1][16 * 2 + 12] == 0 && c.cup[0][16 * 4] == 0);
    memcpy(e, c.cup[0] + 16, 16); assert(e[0] == 124 && e[1] == 1461 && e[2] == 12402);   // the platform prefix label
    assert(c.race_map[5][0] == 26 && c.race_map[5][1] == 1 && c.race_map[8][0] == -1 && c.arena_map[0][0] == -1);
    // the main menu's line: at most one menutext row
    char withmenu[2048]; snprintf(withmenu, sizeof withmenu, "%smenutext\tT_PortBy_00\t12600\n", TABLE);
    assert(mk8_cups_parse(withmenu, LIST, &c) == 0 && !strcmp(c.menu_pane, "T_PortBy_00") && c.menu_label == 12600 && c.ncups == 2);
    assert(mk8_cups_parse(TABLE, LIST, &c) == 0 && !c.menu_pane[0]);
    snprintf(withmenu, sizeof withmenu, "%smenutext\tA\t1\nmenutext\tB\t2\n", TABLE); assert(mk8_cups_parse(withmenu, LIST, &c) > 0);
    snprintf(withmenu, sizeof withmenu, "%smenutext\tT x\t1\n", TABLE); assert(mk8_cups_parse(withmenu, LIST, &c) > 0);
    // refused: nothing is taken
    assert(mk8_cups_parse("cup\tx\tBoo\tA\tB\tC\tD\n", LIST, &c) == 1 && c.ncups == 0);
    assert(mk8_cups_parse("cup\t1\tBoo\tA\tB\tC\tD\ntrack\tA\t1\t-\tX\n", LIST, &c) == -1);   // tracks B, C, D have no row
    assert(mk8_cups_parse("cup\t1\tB o\tA\tB\tC\tD\n", LIST, &c) == 1);
    assert(mk8_cups_parse("track\tA\t1\t-\tX\n", LIST, &c) == -1);   // no cup
    assert(mk8_cups_parse("cup\t1\tBoo\tA\tB\tC\n", LIST, &c) == 1);
    char big[4096] = ""; for (int i = 0; i < 17; i++) strcat(big, "cup\t1\tBoo\tA\tB\tC\tD\n");
    assert(mk8_cups_parse(big, LIST, &c) == 17);   // 16 extra cups at most
}

static uint8_t obj[0x2460];
static void reg_frame(uint64_t *r) { memset(r, 0, 100 * sizeof *r); }

static void page_turn(int from, int bit) { uint64_t r[100]; reg_frame(r); r[20] = 1u << bit; g_gate(r, P(K_PAGE, from, 0, 0, 0)); }
static int page_button(int c) { uint64_t r[100]; reg_frame(r); r[25] = (uint32_t)c; g_gate(r, P(K_PAGE2, 0, 0, 0, 0)); return (int32_t)r[25]; }
static void test_gates(int with_table) {
    uint64_t r[100];
    memset(&g, 0, sizeof g);
    if (with_table) assert(mk8_cups_parse(TABLE, LIST, &g) == 0);
    g_obj = (uint64_t)(uintptr_t)obj; g_has_pass = 0; g_page = 0;
    uint64_t O = g_obj;
    // cup entries: the game's own, an extra cup's, index out of range (entry 0), another table's
    reg_frame(r); r[8] = O; r[9] = 3; g_gate(r, P(K_CUP, 10, 8, 9, 0)); assert(r[10] == O + 3 * 0x80);
    reg_frame(r); r[8] = O; r[9] = 26; g_gate(r, P(K_CUP, 10, 8, 9, 0));
    assert(r[10] == (with_table ? (uint64_t)(uintptr_t)g.cup[1] : O));
    reg_frame(r); r[8] = O; r[9] = 27; g_gate(r, P(K_CUP, 10, 8, 9, 0)); assert(r[10] == O);
    reg_frame(r); r[8] = O + 8; r[9] = 25; g_gate(r, P(K_CUP, 8, 8, 9, 0)); assert(r[8] == O + 8);
    // map entries, read at +0xC80 / +0x1058
    reg_frame(r); r[8] = O; r[9] = 40; g_gate(r, P(K_MAP_RACE, 9, 8, 9, 0)); assert(r[9] == O + 40 * 8);
    reg_frame(r); r[8] = O; r[9] = 128; g_gate(r, P(K_MAP_RACE, 9, 8, 9, 0));
    if (with_table) { const int32_t *m = (const int32_t *)(uintptr_t)(r[9] + 0xc80); assert(m[0] == 26 && m[1] == 1); } else assert(r[9] == O);
    reg_frame(r); r[8] = O; r[9] = 128; g_gate(r, P(K_MAP_ARENA, 9, 8, 9, 0));
    if (with_table) { const int32_t *m = (const int32_t *)(uintptr_t)(r[9] + 0x1058); assert(m[0] == -1 && m[1] == -1); } else assert(r[9] == O);
    reg_frame(r); r[8] = O; r[9] = 131; g_gate(r, P(K_MAP_RACE, 9, 8, 9, 0)); assert(r[9] == O);   // past the last extra track
    // the track enum's name above 123 (w19 = ID + 1)
    reg_frame(r); r[19] = 125; r[0] = 7; g_gate(r, P(K_NAME, 0, 0, 0, 0));
    assert(with_table ? !strcmp((const char *)(uintptr_t)r[0], "CT_31") : r[0] == 0);
    reg_frame(r); r[19] = 200; g_gate(r, P(K_NAME, 0, 0, 0, 0)); assert(r[0] == 0);
    // the pass check: an extra cup is there, the pass's own cups and beyond keep "none"
    int32_t cup = 26; reg_frame(r); r[1] = (uint64_t)(uintptr_t)&cup; g_gate(r, P(K_PASS, 0, 0, 0, 0)); assert(r[9] == (with_table ? 0u : 3u));
    cup = 24; g_gate(r, P(K_PASS, 0, 0, 0, 0)); assert(r[9] == 3);
    assert(mk8_cups_trophy_cup(26) == (with_table ? 1 : 26) && mk8_cups_trophy_cup(23) == 23 && mk8_cups_trophy_cup(24) == 24);   // the trophy pictures an extra cup shows
    // cup name labels
    uint32_t labels[26] = {1301}; labels[3] = 1304;
    reg_frame(r); r[8] = (uint64_t)(uintptr_t)labels; r[9] = 3; g_gate(r, P(K_CUPLABEL, 0, 0, 0, 0)); assert(r[0] == 1304);
    r[9] = 25; g_gate(r, P(K_CUPLABEL, 0, 0, 0, 0)); assert(r[0] == (with_table ? 12301u : 0u));
    // course picture names
    const char *own = "Gu_FirstCircuit_00"; int32_t id = 124;
    reg_frame(r); r[8] = (uint64_t)(uintptr_t)&own; r[21] = (uint64_t)(uintptr_t)&id; g_gate(r, P(K_PICT, 0, 0, 0, 0));
    assert(with_table ? !strcmp((const char *)(uintptr_t)r[20], "CT_31_00") : r[20] == (uint64_t)(uintptr_t)own);
    id = 27; g_gate(r, P(K_PICT, 0, 0, 0, 0)); assert(r[20] == (uint64_t)(uintptr_t)own);
    // the cup select's pages: without the pass the second shows the extra cups (none past the last)
    page_turn(0, 12); assert(page_button(13) == (with_table ? 26 : 13) && page_button(14) == (with_table ? -1 : 14));
    uint8_t screen[0x5b0] = {0};
    reg_frame(r); r[19] = (uint64_t)(uintptr_t)screen; g_gate(r, P(K_PAGE, 2, 0, 0, 0)); assert(r[1] == (with_table ? 3u : 5u) && screen[0x5a3] == with_table);   // another page of the second's comes
    page_turn(1, 12); reg_frame(r); r[19] = (uint64_t)(uintptr_t)screen; screen[0x5a3] = 0; g_gate(r, P(K_PAGE, 2, 0, 0, 0)); assert(r[1] == 5 && !screen[0x5a3]);   // back to the first
    reg_frame(r); r[24] = 4; g_gate(r, P(K_PAGE2, 1, 0, 0, 0)); assert(r[24] == 4 && g_page == 0);
    for (int32_t b = -1; b < 2; b++) { reg_frame(r); r[20] = (uint64_t)(uintptr_t)&b; g_gate(r, P(K_PAGE2, 3, 0, 0, 0)); assert(r[1] == (b >= 0)); }   // a button without a cup is not shown
    reg_frame(r); g_gate(r, P(K_PAGE2, 2, 0, 0, 0)); assert(!strcmp((const char *)(uintptr_t)r[8], "N_Btn_00"));
    if (with_table) {   // with the pass and 16 cups: R base, the pass's, the extra cups' two, base; L the other way around
        g_has_pass = 1; g.ncups = 16;
        page_turn(0, 12); assert(page_button(12) == 12 && page_button(23) == 23);
        page_turn(1, 12); assert(page_button(12) == 25 && page_button(23) == 36);
        page_turn(1, 12); assert(page_button(12) == 37 && page_button(15) == 40 && page_button(16) == -1);
        page_turn(1, 12); assert(g_page == 0);
        page_turn(0, 11); assert(page_button(12) == 37);
        page_turn(1, 11); page_turn(1, 11); assert(g_page == 1); page_turn(1, 11); assert(g_page == 0);
        page_turn(0, 5); assert(g_page == 1);   // the cursor goes as R
        g_has_pass = 0; page_turn(0, 12); assert(g_page == 2); page_turn(1, 11); assert(g_page == 0); g_has_pass = 1;
        // the page of a cup the screen looks for
        uint8_t fsp[0x20] = {0}; const struct { int cup, page, w8; } look[] = {{5, 0, 12}, {14, 1, 0}, {25, 2, 0}, {36, 2, 0}, {37, 3, 0}, {40, 3, 0}, {24, 0, 12}, {-1, 0, 12}};
        for (int i = 0; i < 8; i++) {
            int32_t cup2 = look[i].cup; memcpy(fsp + 8, &cup2, 4);
            reg_frame(r); r[GATE_SP] = (uint64_t)(uintptr_t)fsp - 16; r[8] = 25; g_gate(r, P(K_PAGE, 3, 0, 0, 0)); assert(g_page == look[i].page && (int)r[8] == look[i].w8);
        }
        // the cursor on a button without a cup goes to a cup of its page; anywhere else, and while the page turns, a function that returns at once
        static uint8_t code[16]; t_main = code;
        static uint64_t scr[0x5b0 / 8], mgr[0x40 / 8], button[12][0x3d8 / 8]; uint32_t *cur = (uint32_t *)((uint8_t *)mgr + 0x30);
        scr[0x1b0 / 8] = (uint64_t)(uintptr_t)mgr; *(uint32_t *)((uint8_t *)scr + 0x124) = 1; *(uint32_t *)((uint8_t *)scr + 0x1a8) = 1u << 31;
        for (int i = 0; i < 12; i++) { scr[0x4c0 / 8 + i] = (uint64_t)(uintptr_t)button[i]; *(int32_t *)((uint8_t *)button[i] + 0x3d0) = i < 4 ? 37 + i : -1; }
        const struct { uint32_t at; int page, to; } cursor[] = {{2, 3, -1}, {11, 3, 3}, {4, 3, 3}, {7, 3, 1}, {6, 3, 0}, {7, 1, -1}, {12, 3, -1}};
        for (int i = 0; i < 7; i++) {
            *cur = cursor[i].at; g_page = cursor[i].page;
            reg_frame(r); r[19] = (uint64_t)(uintptr_t)scr; g_gate(r, P(K_PAGE, 4, 0, 0, 0));
            assert(r[8] == (uint64_t)(uintptr_t)code + (cursor[i].to >= 0 ? 0x8af3f4 : 0x8ade84));
            if (cursor[i].to >= 0) assert(r[0] == (uint64_t)(uintptr_t)mgr && r[1] == 0 && (int)r[2] == cursor[i].to && r[3] == 0 && r[4] == 1 && r[5] == 0);
            reg_frame(r); r[19] = (uint64_t)(uintptr_t)scr; g_gate(r, P(K_PAGE, 5, 0, 0, 0)); assert(r[8] == cursor[i].at && *(uint32_t *)((uint8_t *)scr + 0x5a8) == cursor[i].at);
        }
        *cur = 11; g_page = 3; *(uint32_t *)((uint8_t *)scr + 0x124) = 4; reg_frame(r); r[19] = (uint64_t)(uintptr_t)scr; g_gate(r, P(K_PAGE, 4, 0, 0, 0)); assert(r[8] == (uint64_t)(uintptr_t)code + 0x8ade84);
        t_main = NULL;
        g_page = 0; setenv("DM_COOP", "1", 1);   // local wireless play: never the extra cups
        page_turn(0, 11); assert(page_button(12) == 12 && g_page == 0);
        reg_frame(r); r[8] = 12; g_gate(r, P(K_PAGE, 3, 0, 0, 0)); assert(r[8] == 12); reg_frame(r); r[19] = (uint64_t)(uintptr_t)screen; g_gate(r, P(K_PAGE, 2, 0, 0, 0)); assert(r[1] == 5);
        // local wireless that is off, as hle_coop.c reads it (a player's own DM_COOP=off, which also ends the ready start): the extra cups
        const char *off[] = {"off", "0", ""};
        for (int i = 0; i < 3; i++) { g_page = 0; setenv("DM_COOP", off[i], 1); page_turn(0, 11); assert(page_button(12) == 37 && g_page == 3); }
        // Peanuts Local's ready start (every plain start since 0.2.0, issue #2546): DM_COOP=auto with the start's mods value. Only a console with the same
        // value is let in, so the extra cups stay; without a value, or with none that compares (zero, unreadable, not 16 hex digits), they go
        setenv("DM_COOP", "auto", 1);
        g_page = 0; setenv("DM_COOP_MODS", "5f1d3c2b9a8e7d60", 1); page_turn(0, 11); assert(page_button(12) == 37 && g_page == 3);
        reg_frame(r); r[19] = (uint64_t)(uintptr_t)screen; g_gate(r, P(K_PAGE, 2, 0, 0, 0)); assert(r[1] != 5);   // the page's own state, not "back to the first"
        const char *none[] = {"0000000000000000", "unreadable", "5f1d3c2b9a8e7d6", "5f1d3c2b9a8e7d6g", ""};
        for (int i = 0; i < 5; i++) { g_page = 0; setenv("DM_COOP_MODS", none[i], 1); page_turn(0, 11); assert(page_button(12) == 12 && g_page == 0); }
        unsetenv("DM_COOP_MODS"); g_page = 0; setenv("DM_COOP", "host:11452", 1); page_turn(0, 11); assert(page_button(12) == 12 && g_page == 0);
        unsetenv("DM_COOP"); g_has_pass = 0; g.ncups = 2;
    }
    // track records: positions of the table are the game's; an extra track's (position 107 + k) is a copy of its stand-in's with its own pointers moved
    static uint8_t recs[96 * 0x1a0], recs2[96 * 0x1a0];
    for (int i = 0; i < 96; i++) {
        recs[i * 0x1a0] = (uint8_t)i; recs[i * 0x1a0 + 0x94] = 'g';
        uint64_t self = (uint64_t)(uintptr_t)(recs + i * 0x1a0 + 0x94); memcpy(recs + i * 0x1a0 + 0x88, &self, 8);
    }
    memcpy(recs2, recs, sizeof recs2); memset(recs2 + 50 * 0x1a0 + 0xc, 0xff, 4);   // a second table with one empty entry (50)
    for (int i = 0; i < 96; i++) { uint64_t self = (uint64_t)(uintptr_t)(recs2 + i * 0x1a0 + 0x94); memcpy(recs2 + i * 0x1a0 + 0x88, &self, 8); }
    reg_frame(r); r[9] = 5; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)recs; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert(r[12] == r[11] + 5 * 0x1a0);
    reg_frame(r); r[9] = 107 + 1; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)recs; g_gate(r, P(K_REC, 12, 9, 10, 11));
    if (with_table) {
        const uint8_t *e = (const uint8_t *)(uintptr_t)r[12]; uint64_t p; memcpy(&p, e + 0x88, 8); int32_t mark; memcpy(&mark, e + 0xc, 4);
        // no empty entry: track 124's stand-in (ID 16, position 0), emptied: -1 at +0xc and an empty ghost name, the stand-in's own entry untouched
        assert((uintptr_t)e != (uintptr_t)recs + 108 * 0x1a0 && e[0] == 0 && p == (uint64_t)(uintptr_t)(e + 0x94) && mark == -1 && e[0x94] == 0 && recs[0x94] == 'g');
        reg_frame(r); r[9] = 108; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)recs; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert((const uint8_t *)(uintptr_t)r[12] == e);   // the same entry again
        reg_frame(r); r[9] = 107; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)recs; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert(((const uint8_t *)(uintptr_t)r[12])[0] == 1);   // ID 17: position 1
        // a table with an empty entry: the copy is that entry's, its string moved with it
        reg_frame(r); r[9] = 107; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)recs2; g_gate(r, P(K_REC, 12, 9, 10, 11));
        e = (const uint8_t *)(uintptr_t)r[12]; memcpy(&p, e + 0x88, 8);
        assert(e[0] == 50 && e[0x94] == 'g' && p == (uint64_t)(uintptr_t)(e + 0x94));
    } else assert(r[12] == r[11] + 108 * 0x1a0);
    // the course picture loop: cmp w20, #(123 + extra tracks)
    for (uint32_t v = 120; v < 140; v++) {
        reg_frame(r); r[20] = v; g_gate(r, P(K_LOOP, 20, 0, 0, 0));
        int z = (r[NZCV] >> 30) & 1; assert(z == (v == 123u + (with_table ? 8u : 0u)));
    }
    // the in-race cup icon: the cup at [sp + 0x2c] (the gate block's sp + 16)
    uint8_t stack[0x100] = {0}; int32_t c26 = 26; memcpy(stack + 16 + 0x2c, &c26, 4);
    const char *names[24] = {"Kinoko"}; names[23] = "Togezo";
    reg_frame(r); r[GATE_SP] = (uint64_t)(uintptr_t)stack; r[8] = (uint64_t)(uintptr_t)names; r[9] = 23; g_gate(r, P(K_ICON, 31, 0x2c & 31, 0x2c >> 5, 0));
    assert(with_table ? !strcmp((const char *)(uintptr_t)r[2], "Coin") : !strcmp((const char *)(uintptr_t)r[2], "Togezo"));
    // Mario Kart TV's: the cup at [x29 - 0x54] (offset -84: 10 bits two's complement)
    int32_t c25 = 25; memcpy(stack + 0x80 - 0x54, &c25, 4); int off = -0x54 & 0x3ff;
    reg_frame(r); r[29] = (uint64_t)(uintptr_t)(stack + 0x80); r[8] = (uint64_t)(uintptr_t)names; r[9] = 0; g_gate(r, P(K_ICON, 29, off & 31, off >> 5, 0));
    assert(with_table ? !strcmp((const char *)(uintptr_t)r[2], "Boo") : !strcmp((const char *)(uintptr_t)r[2], "Kinoko"));
    // the cup enum's name for cup + 1: null past 24 (the game's), an extra cup's icon name
    reg_frame(r); r[19] = 27; g_gate(r, P(K_NAME, 1, 0, 0, 0)); assert(with_table ? !strcmp((const char *)(uintptr_t)r[0], "Coin") : r[0] == 0);
    r[19] = 25; r[0] = 1; g_gate(r, P(K_NAME, 1, 0, 0, 0)); assert(r[0] == 0);   // the battle cup (24) has no name either
    r[19] = 34; r[0] = 1; g_gate(r, P(K_NAME, 1, 0, 0, 0)); assert(r[0] == 0);
    // the icon preload loop: the game's last file (x8), then each extra cup's two icon files, then Z (and the next pass starts again)
    uint8_t psp[0x40] = {0}; const char *last = "UI/cmn/race/ym_CupIconCharger11_Line^s.bntx";
    for (int pass = 0; pass < 2; pass++) {
        int n = 0;
        for (;;) {
            reg_frame(r); r[GATE_SP] = (uint64_t)(uintptr_t)psp - 16; r[8] = (uint64_t)(uintptr_t)last; r[19] = 0x1900; r[20] = 0x2000;
            g_gate(r, P(K_PRELOAD, 0, 0, 0, 0));
            if ((r[NZCV] >> 30) & 1) break;
            uint64_t vt, str; memcpy(&vt, psp, 8); memcpy(&str, psp + 8, 8);
            assert(r[0] == 0x1900 && r[1] == (uint64_t)(uintptr_t)psp && vt == 0x2000);
            const char *f = (const char *)(uintptr_t)str;
            if (n == 0) assert(f == last);
            if (n == 1) assert(!strcmp(f, "UI/cmn/race/ym_CupIconBoo_130x130^h.bntx"));
            if (n == 4) assert(!strcmp(f, "UI/cmn/race/ym_CupIconCoin_Line^s.bntx"));
            n++;
        }
        assert(n == (with_table ? 5 : 1));
    }
    // the course sound's track ID for its sound rows: an extra track's is its bank track's (CT_31: Gu_MarioCircuit, 16), any other its own
    uint8_t snd[0x500] = {0}; int32_t sid = 124; memcpy(snd + 0x494, &sid, 4);
    reg_frame(r); r[19] = (uint64_t)(uintptr_t)snd; g_gate(r, P(K_SOUND, 9, 19, 0, 0)); assert(r[9] == (with_table ? 16u : 124u));
    sid = 40; memcpy(snd + 0x494, &sid, 4); g_gate(r, P(K_SOUND, 9, 19, 0, 0)); assert(r[9] == 40);
    // its sound object: stored as the game does; a null one on an extra track drops the row at +0x1d8 too
    uint64_t row = 0x1234, so;
    memcpy(snd + 0x1d8, &row, 8); r[0] = 0x5678; g_gate(r, P(K_SNDOBJ, 0, 0, 0, 0));
    memcpy(&so, snd + 0x1e0, 8); assert(so == 0x5678); memcpy(&so, snd + 0x1d8, 8); assert(so == row);
    r[0] = 0; g_gate(r, P(K_SNDOBJ, 0, 0, 0, 0)); memcpy(&so, snd + 0x1d8, 8); assert(so == row);   // ID 40: the game's own track keeps its row
    sid = 124; memcpy(snd + 0x494, &sid, 4); g_gate(r, P(K_SNDOBJ, 0, 0, 0, 0));
    memcpy(&so, snd + 0x1d8, 8); assert(so == (with_table ? 0 : row)); memcpy(&so, snd + 0x1e0, 8); assert(so == 0);
}

// The records file: a ghost list entry the game changed is written at UserSave's commit and comes back, found by its table's place and its track's folder; entries of another run
// that this run did not touch stay in the file. The record itself is made of the list's entry, as the game makes its own
static uint8_t g_savebuf[0xb6530 + 2 * 96 * 0x1a0] __attribute__((aligned(16))), g_ghosts[2 * 96 * 0x5c] __attribute__((aligned(16)));
static uint64_t g_list[0x190 / 8];
static uint64_t test_save(void) { return (uint64_t)(uintptr_t)g_savebuf; }
static void forget_run(void) {   // a new run: no host entries, the file not read yet
    for (int b = 0; b < 32; b++) { free(g_rec[b].mem); memset(&g_rec[b], 0, sizeof g_rec[b]); }
    free(g_saved); g_saved = NULL; g_nsaved = 0; g_saved_read = 0;
}
static void test_records_file(void) {
    char dir[512]; snprintf(dir, sizeof dir, "%s/t_mk8_cups.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    assert(mkdtemp(dir)); setenv("DM_SAVE", dir, 1);
    memset(&g, 0, sizeof g); assert(mk8_cups_parse(TABLE, LIST, &g) == 0);
    g_save_object = test_save; forget_run();
    uint64_t base = (uint64_t)(uintptr_t)g_savebuf + 0x530, list = (uint64_t)(uintptr_t)g_ghosts, lo = (uint64_t)(uintptr_t)g_list;
    memcpy(g_savebuf + 0x160, &lo, 8); g_list[0x188 / 8] = list;
    for (int i = 0; i < 96; i++) { uint8_t *e = g_savebuf + 0x530 + i * 0x1a0; memset(e + 0xc, 0xff, 4); uint64_t self = (uint64_t)(uintptr_t)(e + 0x94); memcpy(e + 0x88, &self, 8); }
    for (int i = 0; i < 2 * 96; i++) memset(g_ghosts + i * 0x5c, 0xff, 4);
    uint64_t r[100]; reg_frame(r); r[9] = 107 + 2; r[10] = 0x5c; r[11] = list; g_gate(r, P(K_REC, 12, 9, 10, 11));
    uint8_t *e = (uint8_t *)(uintptr_t)r[12]; int32_t pos = 109, none = -1; memcpy(e, &pos, 4); e[0x24] = 2; e[0x25] = 45;   // a ghost of CT_32's
    cups_save_commit_extra("CommonSave", dir);
    assert(cups_save_hidden(REC_FILE) && !cups_save_hidden("userdata.dat") && !cups_save_hidden("sg109.dat"));   // the game's directory lists leave it out
    char path[600]; snprintf(path, sizeof path, "%s/%s", dir, REC_FILE); assert(access(path, F_OK) != 0);   // only UserSave carries it
    cups_save_commit_extra("UserSave", dir); assert(access(path, F_OK) == 0);
    // with it the extra tracks' ghosts, of whose three digits the game reads two
    assert(cups_save_hidden("sg109.dat") && cups_save_hidden("fg170.dat") && !cups_save_hidden("sg15.dat") && !cups_save_hidden("dg109.dat") && !cups_save_hidden("sg1a9.dat"));
    forget_run(); setenv("DM_SAVE", dir, 1);
    reg_frame(r); r[9] = 107 + 2; r[10] = 0x5c; r[11] = list; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert(*(int32_t *)(uintptr_t)r[12] == -1);   // the ghost's file is gone: no entry
    char ghost[600]; snprintf(ghost, sizeof ghost, "%s/sg109.dat", dir); FILE *gf = fopen(ghost, "wb"); assert(gf); fclose(gf); forget_run();
    // after a restart: the fill of the records goes on over the extra tracks that have a ghost, here one; the game's own 96 passes keep their registers
    reg_frame(r); r[24] = 3; r[25] = base + 0x198 + 93 * 0x1a0; r[26] = list + 0x2c + 92 * 0x5c; g_gate(r, P(K_PAGE2, 6, 0, 0, 0)); assert(r[24] == 3 && r[25] == base + 0x198 + 93 * 0x1a0 && r[26] == list + 0x2c + 92 * 0x5c);   // the gate runs before the add
    r[24] = 0; r[25] = base + 0x198 + 96 * 0x1a0; r[26] = list + 0x2c + 95 * 0x5c; g_gate(r, P(K_PAGE2, 6, 0, 0, 0));
    uint8_t *l = (uint8_t *)(uintptr_t)(r[26] + 0x5c - 0x2c), *e2 = (uint8_t *)(uintptr_t)(r[25] - 0x198); int32_t v;
    assert(r[24] == 1 && !memcmp(l, &pos, 4) && l[0x24] == 2 && l[0x25] == 45);
    memcpy(&v, e2 + 0xc, 4); assert(v == -1); v = 5; memcpy(e2 + 0xc, &v, 4); v = 3; memcpy(e2 + 0x14, &v, 4); strcpy((char *)e2 + 0x94, "sg109.dat");   // what the game's pass writes
    r[24] = 0; r[25] += 0x1a0; r[26] += 0x5c; g_gate(r, P(K_PAGE2, 6, 0, 0, 0)); assert(r[24] == 0);   // no further one
    uint64_t list2 = list + 96 * 0x5c;   // the other class has no ghost
    r[24] = 0; r[25] = base + 0x9c00 + 0x198 + 96 * 0x1a0; r[26] = list2 + 0x2c + 95 * 0x5c; g_gate(r, P(K_PAGE2, 6, 0, 0, 0)); assert(r[24] == 0);
    uint64_t p; memcpy(&p, e2 + 0x88, 8); assert(p == (uint64_t)(uintptr_t)(e2 + 0x94));
    reg_frame(r); r[9] = 107 + 2; r[10] = 0x1a0; r[11] = base; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert((uint8_t *)(uintptr_t)r[12] == e2);
    reg_frame(r); r[9] = 107 + 2; r[10] = 0x1a0; r[11] = base - 0x530; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert((uint8_t *)(uintptr_t)r[12] + 0x530 == e2);   // the block's address without +0x530
    uint8_t *copy = malloc(0x200); reg_frame(r); r[GATE_SP] = (uint64_t)(uintptr_t)copy - 0x13900 - 16;   // the ghost menu's copy of the block on its stack: the same record
    r[9] = 107 + 2; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)copy; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert((uint8_t *)(uintptr_t)r[12] == e2);
    reg_frame(r); r[GATE_SP] = (uint64_t)(uintptr_t)copy - 0xd0 - 16;   // its copy of the staff ghosts' tables: the staff tables' entry, an empty one
    r[9] = 107 + 2; r[10] = 0x1a0; r[11] = (uint64_t)(uintptr_t)copy; g_gate(r, P(K_REC, 12, 9, 10, 11));
    uint64_t staff = r[12]; memcpy(&v, (uint8_t *)(uintptr_t)staff + 0xc, 4); assert((uint8_t *)(uintptr_t)staff != e2 && v == -1); free(copy);
    reg_frame(r); r[9] = 107 + 2; r[10] = 0x1a0; r[11] = base - 0x530 + 0xb6530; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert(r[12] == staff);
    reg_frame(r); r[9] = 5; r[10] = 0x1a0; r[11] = base - 0x530; g_gate(r, P(K_REC, 12, 9, 10, 11)); assert(r[12] == base - 0x530 + 5 * 0x1a0);   // the game's own track keeps its place
    t_x18 = (void *)0x1a0; reg_frame(r); r[18] = 7; r[9] = 5; r[11] = base; g_gate(r, P(K_REC, 12, 9, 18, 11)); assert(r[12] == base + 5 * 0x1a0);   // the guest's x18 is the thread slot's
    reg_frame(r); r[8] = (uint32_t)-1; g_gate(r, P(K_PAGE2, 4, 0, 0, 0)); assert(r[8] == 0);   // no ghost at all: the first place
    r[8] = 3; g_gate(r, P(K_PAGE2, 4, 0, 0, 0)); assert(r[8] == 3);
    reg_frame(r); r[19] = base; g_gate(r, P(K_PAGE2, 5, 0, 0, 0));   // the tables are emptied before the next fill
    int32_t w[7]; memcpy(w, e2, sizeof w); assert(w[0] == -1 && w[3] == -1 && w[4] == 0 && w[5] == 4 && w[6] == 2);
    reg_frame(r); r[9] = 107; r[10] = 0x5c; r[11] = list; g_gate(r, P(K_REC, 12, 9, 10, 11));   // another track: an empty entry, not CT_32's, and nothing to keep
    memcpy(&v, (uint8_t *)(uintptr_t)r[12], 4); assert(v == -1);
    cups_save_commit_extra("UserSave", dir); forget_run();
    rec_read_saved(); assert(g_nsaved == 1 && g_saved[0].stride == 0x5c);   // CT_32's ghost, and no record
    forget_run(); reg_frame(r); r[9] = 107 + 2; r[10] = 0x5c; r[11] = list; g_gate(r, P(K_REC, 12, 9, 10, 11)); memcpy((uint8_t *)(uintptr_t)r[12], &none, 4);   // the ghost deleted
    cups_save_commit_extra("UserSave", dir); forget_run();
    r[24] = 0; r[25] = base + 0x198 + 96 * 0x1a0; r[26] = list + 0x2c + 95 * 0x5c; g_gate(r, P(K_PAGE2, 6, 0, 0, 0)); assert(r[24] == 0);   // stays deleted
    remove(path); forget_run();
    // an extra cup's trophies: the host's entry, not the save's block; each user's own, kept in the file and read back; a cup of the game's keeps the save's block
    static uint8_t block[2][0x800] __attribute__((aligned(16))), block2[2][0x800] __attribute__((aligned(16))); static uint64_t user[2][0x200 / 8];
    for (int u = 0; u < 2; u++) { uint64_t o = (uint64_t)(uintptr_t)user[u]; user[u][0x188 / 8] = (uint64_t)(uintptr_t)block[u]; memcpy(g_savebuf + 0xf8 + 8 * u, &o, 8); }
    uint64_t b1 = (uint64_t)(uintptr_t)block[1]; assert(mk8_cups_trophy_block(b1, 23) == b1 && mk8_cups_trophy_block(b1, 24) == b1);
    uint8_t *x = (uint8_t *)(uintptr_t)mk8_cups_trophy_block(b1, 26); x[0x688 + 2 * 32 + 26] = 2; x[0x588 + 4 * 32 + 26] = 3;
    assert(((uint8_t *)(uintptr_t)mk8_cups_trophy_block(b1, 25))[0x688 + 2 * 32 + 25] == 0 && ((uint8_t *)(uintptr_t)mk8_cups_trophy_block((uint64_t)(uintptr_t)block[0], 26))[0x688 + 2 * 32 + 26] == 0);
    for (int i = 0; i < 0x800; i++) assert(!block[0][i] && !block[1][i]);
    cups_save_commit_extra("UserSave", dir); assert(access(path, F_OK) == 0); forget_run();
    for (int u = 0; u < 2; u++) user[u][0x188 / 8] = (uint64_t)(uintptr_t)block2[u];   // another run: the blocks elsewhere
    x = (uint8_t *)(uintptr_t)mk8_cups_trophy_block((uint64_t)(uintptr_t)block2[1], 26); assert(x[0x688 + 2 * 32 + 26] == 2 && x[0x588 + 4 * 32 + 26] == 3 && x[0x688 + 26] == 0);
    remove(path); remove(ghost); assert(!rmdir(dir)); forget_run(); g_save_object = save_object;
}

// An extra track's music: while it is raced, a course stream (_N, _F) is its own; another track's race, other streams and other files keep their path
static void test_music(void) {
    assert(mk8_cups_parse(TABLE, LIST, &g) == 0);
    uint64_t r[100]; uint8_t snd[0x500] = {0}; int32_t id = 124; memcpy(snd + 0x494, &id, 4);
    reg_frame(r); r[19] = (uint64_t)(uintptr_t)snd; g_gate(r, P(K_SOUND, 9, 19, 0, 0));   // the course sound's set-up of CT_31's race
    const char *a = cups_rom_redirect("/Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_N.bfstm");
    assert(a && !strcmp(a, "/Audio/Resource/Stream/pBGM_CT_31_N.bfstm"));
    a = cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_F.bfstm"); assert(a && !strcmp(a, "Audio/Resource/Stream/pBGM_CT_31_F.bfstm"));
    assert(!cups_rom_redirect("/Audio/Resource/Stream/BGM_MENU_SINGLE_MULTI.bfstm") && !cups_rom_redirect("/Audio/Resource/Stream/pBGM_WU_OCEAN_REPLAY.bfstm")
           && !cups_rom_redirect("/Audio/Resource/Stream/pBGM_WU_SNOW_MOUNTAIN_LAP2.bfstm") && !cups_rom_redirect("/Course/CT_31/Course.bars"));
    id = 40; memcpy(snd + 0x494, &id, 4); g_gate(r, P(K_SOUND, 9, 19, 0, 0));   // a track of the game's own
    assert(!cups_rom_redirect("/Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_N.bfstm"));
}

// The race music's second version: a switch where the mods have the race's B; the race's own streams then play the version chosen, until the next race
static void race(int32_t id) { uint64_t r[100]; uint8_t snd[0x500] = {0}; memcpy(snd + 0x494, &id, 4); reg_frame(r); r[19] = (uint64_t)(uintptr_t)snd; g_gate(r, P(K_SOUND, 9, 19, 0, 0)); }
static int is(const char *a, const char *want) { return a && !strcmp(a, want); }
static void test_music_switch(void) {
    char dir[512], p[700]; snprintf(dir, sizeof dir, "%s/t_mk8_music.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp"); assert(mkdtemp(dir));
    const char *sub[] = {"Audio", "Audio/Resource", "Audio/Resource/Stream"}, *b[] = {"pBGM_CT_31_B_N", "pBGM_WU_OCEAN_B_N"};
    for (int i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s/%s", dir, sub[i]); assert(!mkdir(p, 0755)); }
    for (int i = 0; i < 2; i++) { snprintf(p, sizeof p, "%s/Audio/Resource/Stream/%s.bfstm", dir, b[i]); FILE *f = fopen(p, "wb"); assert(f); fclose(f); }
    setenv("DM_ROMFS_OVERLAY", dir, 1);
    assert(mk8_cups_parse(TABLE, LIST, &g) == 0);
    race(124);   // CT_31, an extra track: the music playing is its bank track's name
    assert(mk8_cups_music_switch("pBGM_WU_FIRST_CIRCUIT_N"));
    assert(is(cups_rom_redirect("/Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_N.bfstm"), "/Audio/Resource/Stream/pBGM_CT_31_B_N.bfstm"));
    assert(is(cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_F.bfstm"), "Audio/Resource/Stream/pBGM_CT_31_B_F.bfstm"));
    assert(mk8_cups_music_switch("pBGM_WU_FIRST_CIRCUIT_F"));   // back to its first version (on the last lap)
    assert(is(cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_F.bfstm"), "Audio/Resource/Stream/pBGM_CT_31_F.bfstm"));
    race(123); assert(!mk8_cups_music_switch("pBGM_WU_DOSSUN_N"));   // CT_30 has no B
    assert(is(cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_DOSSUN_N.bfstm"), "Audio/Resource/Stream/pBGM_CT_30_N.bfstm"));
    race(124); assert(mk8_cups_music_switch("pBGM_WU_FIRST_CIRCUIT_N"));
    race(124); assert(is(cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_FIRST_CIRCUIT_N.bfstm"), "Audio/Resource/Stream/pBGM_CT_31_N.bfstm"));   // a new race: its first version
    assert(!mk8_cups_music_switch("BGM_START_GRID_GP") && !mk8_cups_music_switch("pBGM_WU_OCEAN_REPLAY") && !mk8_cups_music_switch(NULL));
    race(40); assert(!mk8_cups_music_switch("pBGM_WU_OCEAN_N") && !cups_rom_redirect("Audio/Resource/Stream/pBGM_WU_OCEAN_N.bfstm"));   // a track of the game's own keeps its music
    race(-1); assert(!mk8_cups_music_switch("pBGM_WU_OCEAN_N"));   // no race
    for (int i = 0; i < 2; i++) { snprintf(p, sizeof p, "%s/Audio/Resource/Stream/%s.bfstm", dir, b[i]); remove(p); }
    for (int i = 2; i >= 0; i--) { snprintf(p, sizeof p, "%s/%s", dir, sub[i]); rmdir(p); }
    rmdir(dir); unsetenv("DM_ROMFS_OVERLAY");
}

// The songs: the game's language from the message archive it opens, its rows of the mod's table, by stream name, version and lap; an extra track by its folder
static int t16(const uint16_t *t, const char *ascii) { for (int i = 0; ; i++) { if (t[i] != (uint8_t)ascii[i]) return 0; if (!ascii[i]) return 1; } }
static void test_songs(void) {
    char dir[512], p[700]; snprintf(dir, sizeof dir, "%s/t_mk8_songs.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp"); assert(mkdtemp(dir));
    snprintf(p, sizeof p, "%s/Peanuts", dir); assert(!mkdir(p, 0755));
    snprintf(p, sizeof p, "%s/Peanuts/songs.tsv", dir);
    FILE *f = fopen(p, "wb"); assert(f);
    fputs("EUde\tCT_32\tA\tN\tMeer\tKomponist\nEUen\tCT_32\tA\tN\tOcean\tSomeone\nEUen\tCT_32\tB\tN\tOcean B\tOther\nEUen\tCT_31\tA\tN\tPok\xc3\xa9mon \xf0\x9f\x8e\xb5\tNintendo\n"
          "EUen\tCT_33\tA\tN\tLaps\tx\nEUen\tCT_33\tA\tF\tLast\tx\nnot a row\n", f); fclose(f);
    setenv("DM_ROMFS_OVERLAY", dir, 1); assert(mk8_cups_parse(TABLE, LIST, &g) == 0);
    uint16_t t[SONG_MAX], a[SONG_MAX];
    race(40); assert(g_nsongs == 0);   // no language yet
    cups_rom_redirect("/UI/cmn/menu.sarc"); cups_rom_redirect("UI/EUen/message.sarcx"); assert(!g_lang[0]);
    cups_rom_redirect("/UI/EUen/message.sarc"); cups_rom_redirect("/UI/EUde/message.sarc"); assert(!strcmp(g_lang, "EUen"));   // the first one is the game's
    unsigned s = mk8_cups_race_serial(); race(125); assert(g_nsongs == 5 && mk8_cups_race_serial() == s + 1 && !mk8_cups_music_version());
    assert(mk8_cups_song("pBGM_WU_OCEAN_N", 0, t, a) && t16(t, "Ocean") && t16(a, "Someone"));
    assert(mk8_cups_song("pBGM_WU_OCEAN_F", 0, t, a) && t16(t, "Ocean") && !mk8_cups_song("pBGM_WU_OCEAN_F", 1, t, a));   // its last lap has no song of its own
    race(126); assert(mk8_cups_song("pBGM_WII_MINE_N", 0, t, a) && t16(t, "Laps") && mk8_cups_song("pBGM_WII_MINE_F", 1, t, a) && t16(t, "Last") && mk8_cups_song("pBGM_WII_MINE_F", 0, t, a) && t16(t, "Last"));
    g_music_b = 1; assert(!mk8_cups_song("pBGM_WII_MINE_N", 0, t, a));
    race(125); g_music_b = 1; assert(mk8_cups_song("pBGM_WU_OCEAN_N", 0, t, a) && t16(t, "Ocean B"));
    race(40); assert(!mk8_cups_song("pBGM_WU_OCEAN_N", 0, t, a));   // a track of the game's own
    race(124); assert(mk8_cups_song("pBGM_WU_FIRST_CIRCUIT_N", 0, t, a) && t[3] == 0xe9 && t[8] == 0xd83c && t[9] == 0xdfb5 && !t[10]);   // CT_31, by its folder
    race(123); assert(!mk8_cups_song("pBGM_WU_DOSSUN_N", 0, t, a) && !mk8_cups_song("BGM_TITLE", 0, t, a) && !mk8_cups_song(NULL, 0, t, a));
    uint16_t big[SONG_MAX]; char longer[200]; memset(longer, 'x', 199); longer[199] = 0; utf16(big, longer); assert(big[SONG_MAX - 2] == 0);
    remove(p); snprintf(p, sizeof p, "%s/Peanuts", dir); rmdir(p); rmdir(dir); unsetenv("DM_ROMFS_OVERLAY");
}

int main(void) {
    mk8_cups_attach();   // as the library's init: its gate and hooks
    assert(g_gate && t_gate_number == OBS_MK8_CUPS && t_hooks && t_hooks->rom_redirect == cups_rom_redirect && t_hooks->save_hidden == cups_save_hidden && t_hooks->save_commit_extra == cups_save_commit_extra);
    test_parse();
    test_gates(0);
    test_gates(1);
    test_music();
    test_music_switch();
    test_songs();
    test_records_file();
    puts("t_mk8_cups: ok");
    return 0;
}
