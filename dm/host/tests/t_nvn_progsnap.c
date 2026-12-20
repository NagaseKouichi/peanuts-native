// A BindProgram record keeps its own copy of the program and its stage keys (dm/gfx/nvn/nvn_progsnap.h; hle_nvn.c nvnCommandBufferBindProgram). Assassin's Creed
// Brotherhood finalized programs during play and its heap reused their memory before the replay thread reached the records that bound them: the replay read the
// program object at the record and found a nonsense stage list (a NULL control section, then one at 0x4000000003), and crashed hashing it. This test records a bind,
// then finalizes the program and fills its memory as the game's heap did, and checks what the replay would read; then the queue's own copies of what it binds
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/nvn/nvn_progsnap.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// a BindProgram record as hle_nvn.c lays it out: the record, then the copy
typedef struct { p_bind_program r; prog_snap_t s; } snap_rec;
static void record_bind(snap_rec *b, const prog_t *p, const uint8_t (*key)[8], uint8_t ok) { b->r.prog = nvn_prog_snap(&b->s, p, key, ok); b->r.stages = 0x1f; }
// a queue's program bindings as vka_dstate holds them (vka.h: bst, cprog, pown) and the replay's bind (vka_draw.c own_prog, vka_state_op OP_BIND_PROGRAM)
typedef struct { const prog_t *bst[8], *cprog; prog_snap_t pown[10]; } qstate_t;
static void q_bind(qstate_t *q, const prog_t *p, unsigned stages) {
    const prog_t *refs[9]; for (unsigned st = 0; st < 8; st++) refs[st] = q->bst[st]; refs[8] = q->cprog;
    const prog_t *bp = nvn_prog_own(q->pown, 10, refs, 9, p);
    if (stages & 0x20) q->cprog = bp;
    for (unsigned st = 0; st < 8; st++) if (st != 5 && (stages >> st & 1)) q->bst[st] = bp;
}
static void q_moved(qstate_t *to, const qstate_t *from) {
    for (unsigned st = 0; st < 8; st++) to->bst[st] = nvn_prog_moved(to->bst[st], from->pown, to->pown, 10);
    to->cprog = nvn_prog_moved(to->cprog, from->pown, to->pown, 10);
}
static int in_pool(const qstate_t *q, const prog_t *p) { uintptr_t a = (uintptr_t)p; return a >= (uintptr_t)q->pown && a < (uintptr_t)(q->pown + 10); }
static uint64_t key_of(const prog_t *p, unsigned st) { uint8_t k[8]; uint64_t v = 0; if (!nvn_prog_snap_key(p, st, k)) return 0; memcpy(&v, k, 8); return v; }

int main(void) {
    static const uint8_t ctl0[0x880], ctl1[0x880];
    uint8_t key[6][8] = {{0}}; uint64_t k0 = 0x1111222233334444ull, k1 = 0x5555666677778888ull; memcpy(key[0], &k0, 8); memcpy(key[1], &k1, 8);

    // the game's program object, in its heap: two stages, keys made at SetShaders
    prog_t *game = malloc(sizeof *game);
    *game = (prog_t){.magic = PROG_MAGIC, .nstage = 2, .serial = 7};
    game->sd[0] = (NVNshaderData){0x4045554e00, ctl0}; game->sd[1] = (NVNshaderData){0x4045554f00, ctl1};
    snap_rec b; memset(&b, 0xcc, sizeof b);
    record_bind(&b, game, (const uint8_t (*)[8])key, 3);

    // the game finalizes the program and its heap reuses the memory before the replay reads the record (the Brotherhood crash: stage 0 without a control section,
    // stage 1's at 0x4000000003, a stage count of 6)
    game->magic = 0; memset(game, 0, sizeof *game); game->nstage = 6; game->serial = 0x4000000003ull; game->sd[1].control = (const void *)(uintptr_t)0x4000000003ull;

    const prog_t *p = b.r.prog;   // what the replay reads (vka_draw.c vka_state_op OP_BIND_PROGRAM, vka_shader.c vka_prog_shaders)
    CHECK(p != game, "the record binds the game's program object: the replay reads its reused memory");
    CHECK(nvn_prog_is_program(p), "the record's program is not a program (magic %08x)", p->magic);
    CHECK(p->serial == 7 && p->nstage == 2, "the record's program has serial %llu and %u stages, not 7 and 2", (unsigned long long)p->serial, p->nstage);
    CHECK(p->sd[0].control == ctl0 && p->sd[1].control == ctl1, "the record's stages are not the ones bound");
    CHECK(key_of(p, 0) == k0 && key_of(p, 1) == k1, "the record does not carry the keys SetShaders made (%llx, %llx)", (unsigned long long)key_of(p, 0), (unsigned long long)key_of(p, 1));
    CHECK(key_of(p, 2) == 0, "a stage the program does not have has a key");

    // a program whose keys SetShaders could not make (its code not placed yet): the copy carries none, prog_key makes them at the first draw as before
    prog_t late = {.magic = PROG_MAGIC, .nstage = 1, .serial = 8}; snap_rec bl; record_bind(&bl, &late, NULL, 0);
    CHECK(bl.r.prog != &late && key_of(bl.r.prog, 0) == 0, "a program without keys at its bind got a key from the record");

    // an object that is no program when it is bound (finalized before the bind): recorded as is, and the replay refuses to read it
    prog_t dead = {.magic = 0, .nstage = 6, .serial = 9}; snap_rec bd; record_bind(&bd, &dead, (const uint8_t (*)[8])key, 3);
    CHECK(bd.r.prog == &dead && !nvn_prog_is_program(bd.r.prog), "a finalized program object was taken as a program");
    CHECK(!nvn_prog_is_program(game), "the reused memory was taken as a program");

    // the queue bindings a finalize drops (vka_exec.c prog_unbind): the owner retires its serial and its records' copies go; a copy of the object retires none, and
    // the owner's bindings stay (Ori and the Will of the Wisps draws with copies, nvn_progkeys.h); a binding of the object itself (a capture's replay) goes as before
    CHECK(nvn_prog_bound_gone(p, game, 7), "the owner's finalize left a record's copy of its serial bound");
    CHECK(!nvn_prog_bound_gone(p, game, 0), "a copy's finalize dropped the owner's binding");
    CHECK(!nvn_prog_bound_gone(p, game, 8), "a finalize dropped another serial's binding");
    CHECK(nvn_prog_bound_gone(&late, &late, 0), "a binding of the finalized object itself stayed");
    CHECK(!nvn_prog_bound_gone(NULL, game, 7), "an empty binding was dropped");

    // the queue's bindings last into later submissions, but a record lives in the game's command memory, which the game reuses once the submission's fence has passed
    // (vka_draw.c vka_state_op OP_BIND_PROGRAM): the queue binds its own copy (nvn_prog_own), one per bind, shared by the stages that bind binds
    qstate_t q; memset(&q, 0, sizeof q);
    prog_t other = {.magic = PROG_MAGIC, .nstage = 1, .serial = 11}; other.sd[0] = (NVNshaderData){0x4045555000, ctl0};
    snap_rec r1, r2; record_bind(&r1, &(prog_t){.magic = PROG_MAGIC, .nstage = 2, .serial = 7, .sd = {{0x4045554e00, ctl0}, {0x4045554f00, ctl1}}}, (const uint8_t (*)[8])key, 3);
    q_bind(&q, r1.r.prog, 0x1f);
    CHECK(q.bst[0] == q.bst[1] && q.bst[0] != r1.r.prog, "the stages of one bind do not share the queue's own copy");
    memset(&r1, 0xcc, sizeof r1);   // the game writes new commands over the record
    CHECK(nvn_prog_is_program(q.bst[0]) && q.bst[0]->serial == 7 && q.bst[0]->nstage == 2 && q.bst[1]->sd[1].control == ctl1,
          "the binding read the reused command memory (serial %llu)", (unsigned long long)q.bst[0]->serial);
    CHECK(key_of(q.bst[1], 1) == k1, "the queue's copy lost the keys SetShaders made");
    record_bind(&r2, &other, NULL, 0); q_bind(&q, r2.r.prog, 0x1);   // a later bind of stage 0 only: stage 1 keeps the first program
    CHECK(q.bst[0]->serial == 11 && q.bst[1]->serial == 7, "rebinding stage 0 changed stage 1's program (%llu, %llu)", (unsigned long long)q.bst[0]->serial, (unsigned long long)q.bst[1]->serial);
    for (unsigned st = 0; st < 8; st++) if (st != 5) { snap_rec rs; prog_t ps = {.magic = PROG_MAGIC, .nstage = 1, .serial = 100 + st}; record_bind(&rs, &ps, NULL, 0); q_bind(&q, rs.r.prog, 1u << st); }
    snap_rec rc; prog_t pc = {.magic = PROG_MAGIC, .nstage = 1, .serial = 200}; record_bind(&rc, &pc, NULL, 0); q_bind(&q, rc.r.prog, 0x20);
    int distinct = 1; for (unsigned st = 0; st < 8; st++) if (st != 5) distinct &= q.bst[st]->serial == 100 + st && in_pool(&q, q.bst[st]);
    CHECK(distinct && q.cprog->serial == 200 && in_pool(&q, q.cprog), "eight programs bound at once do not each have their own copy in the queue's pool");
    // a queue's state copied whole (vka_exec.c vka_rp_queue_activate): its bindings move to the copy's own pool, so the state it came from may change
    qstate_t q2 = q; q_moved(&q2, &q); memset(&q, 0, sizeof q);
    int moved = 1; for (unsigned st = 0; st < 8; st++) if (st != 5) moved &= q2.bst[st]->serial == 100 + st && in_pool(&q2, q2.bst[st]);
    CHECK(moved && q2.cprog->serial == 200, "a copied queue state still names the pool of the state it was copied from");
    CHECK(nvn_prog_bound_gone(q2.bst[3], &(prog_t){0}, 103), "a finalize of the serial left the queue's own copy bound");
    // the program object itself (not a record's copy) is bound as it is, so prog_unbind still drops it at its finalize
    q_bind(&q2, &other, 0x1); CHECK(q2.bst[0] == &other, "the program object itself was copied into the queue's pool");

    free(game);
    if (fails) { printf("t_nvn_progsnap: %d failure(s)\n", fails); return 1; }
    printf("t_nvn_progsnap: ok\n");
    return 0;
}
