"""Keep menu timing at 60 Hz with the supported Android caps in 1.0.1.

The step_* rows can emit the instructions, but cannot set ctx.limit_only.
This patch needs the selected host cap, not the engine frame-step state.
"""
from struct import pack, unpack

from nso_asm import ADRP, B, BEQ

_MAIN = '815a2c19d176789688ff33ea875c26c5'
# Sixth-ticks per update of a 60 Hz timer. Each supported cap divides 360.
_STEPS = {20: 18, 30: 12, 40: 9, 45: 8}


def _timing(ctx):
    # Checked on this main: neither x16 nor x17 is live at any of the
    # eight sites. The pause update uses them in another state, after
    # loading its own values; the shared layout site is a function entry.
    # Read the host limit without selecting the engine frame-step or present mode.
    ctx.limit_only = 1
    here, emit = ctx.here, ctx.emit

    def patch(off, original, why):
        ctx.site(off, original)
        ctx.put(off, [B(off, here())], why)

    def back(off):
        emit(B(here(), off))

    def skip(cond):
        emit(BEQ(here(), here() + 8) | cond)

    def cap():
        emit(ADRP(16, here(), ctx.state))
        emit(0xb9400210)                          # ldr w16,[x16]

    def cases(words, default=()):
        # Switch on the selected cap in w16. A miss takes the original path.
        end = here() + 4 * (sum(3 + len(code) for code in words.values()) + len(default))
        for rate, code in words.items():
            emit(0x7100021f | rate << 10)          # cmp w16,#rate
            emit(BEQ(here(), here() + 4 * (2 + len(code))) | 1)  # b.ne next case
            for word in code:
                emit(word)
            back(end)
        for word in default:
            emit(word)
        assert here() == end

    def units():
        cap()
        cases({rate: (0x52800010 | step << 5,) for rate, step in _STEPS.items()},
              (0x528000d0,))                      # mov w16,#6 (60 / Game owned)

    # State 1 resets the original counter to zero when it opens (0x33dc9c).
    # While in that state only, pack the next even event number in the low
    # half and accrued sixth-ticks in the high half. [sp] carries the updated
    # value for this call (-1 if state 1 did not run); [sp+0xc] holds its step.
    # Neither stack slot is used by the original function.
    patch(0x33e680, 'f30300aa', 'pause menu: initialize the opening scheduler scratch')
    emit(0xaa0003f3)                              # mov x19,x0 (original)
    emit(0x12800010)                              # mov w16,#-1
    emit(0xb90003f0)                              # str w16,[sp]
    back(0x33e684)

    patch(0x33e70c, '686a68b8', 'pause menu: schedule opening events on a 60 Hz timeline')
    emit(0xb8686a68)                              # ldr w8,[x19,x8] (original)
    emit(0x7100011f)                              # cmp w8,#0
    skip(10)                                     # b.ge
    back(0x33e710)                               # leave a negative sentinel to the game
    units()
    emit(0xb9000ff0)                              # str w16,[sp,#0xc]
    emit(0x35000048)                              # cbnz w8,dispatch
    emit(0x52a00188)                              # mov w8,#(12 << 16): first event is due
    dispatch = here()
    emit(0xb90003e8)                              # str w8,[sp]
    emit(0x53107d11)                              # lsr w17,w8,#16
    emit(0x7100323f)                              # cmp w17,#12
    skip(10)                                     # b.ge
    back(0x33ecd0)                               # no event is due
    emit(0x53003d08)                              # uxth w8,w8 (event to pass to the game)
    emit(0xb968d670)                              # ldr w16,[x19,#0x28d4]
    emit(0x6b10051f)                              # cmp w8,w16,lsl #1
    skip(10)                                     # b.ge
    emit(0x14000003)                              # b valid event
    emit(0xb90003e8)                              # str w8,[sp]: stop accumulating if the last element was missing
    back(0x33ecd0)
    emit(0x11000910)                              # add w16,w8,#2
    emit(0x51003231)                              # sub w17,w17,#12
    emit(0x2a114210)                              # orr w16,w16,w17,lsl #16
    emit(0xb90003f0)                              # str w16,[sp]
    back(0x33e710)

    # An intermediate event returns here. At 20 fps there can be two due
    # events in one update. Run both in order; the original last event
    # changes state and returns to the tail instead of returning here.
    patch(0x33ee3c, '68d668b9', 'pause menu: dispatch every due opening event in order')
    emit(0xb968d668)                              # ldr w8,[x19,#0x28d4] (original)
    emit(0x7100051f)                              # cmp w8,#1
    skip(12)                                     # b.gt
    back(0x33ee40)                               # let the original one-item path finish
    emit(0xb94003e8)                              # ldr w8,[sp]
    emit(0x7100011f)                              # cmp w8,#0
    skip(10)                                     # b.ge
    back(0x33ecd0)                               # no scheduler in this call
    back(dispatch)

    # Only the state-1 tail stores the packed counter. When the game enters
    # state 5, restore the original counter format before running its tail.
    patch(0x33ed0c, '090140b9', 'pause menu: carry the fractional opening time across updates')
    emit(0xb9400109)                              # ldr w9,[x8] (original)
    emit(0xb94003f1)                              # ldr w17,[sp]
    emit(0x7100023f)                              # cmp w17,#0
    skip(10)                                     # b.ge
    back(0x33ed10)
    emit(0xb968ce70)                              # ldr w16,[x19,#0x28cc]
    emit(0x7100061f)                              # cmp w16,#1
    skip(0)                                      # b.eq
    emit(0x14000004)                              # b unpack
    emit(0xb9400ff0)                              # ldr w16,[sp,#0xc]
    emit(0x0b104229)                              # add w9,w17,w16,lsl #16
    back(0x33ed24)
    emit(0x53003e29)                              # uxth w9,w17
    emit(0x51000929)                              # sub w9,w9,#2
    back(0x33ed10)

    # Map exactly 1.0 to 60/cap. Child groups receive the already-replaced
    # step, so traversal never scales it twice. Other deltas are untouched.
    patch(0x5d5b30, 'e80f1dfc', 'shared layout animation: normalize the one-frame step')
    emit(0x1e260010)                              # fmov w16,s0
    emit(0x52a7f011)                              # movz w17,#0x3f80,lsl #16 (1.0f bits)
    emit(0x6b11021f)                              # cmp w16,w17
    def float_step(step):
        bits, = unpack('<I', pack('<f', step / 6))
        return (0x52800011 | (bits & 0xffff) << 5,  # movz w17,low
                0x72a00011 | (bits >> 16) << 5,    # movk w17,high,lsl #16
                0x1e270220)                      # fmov s0,w17

    emit(BEQ(here(), here() + 4 * (3 + len(_STEPS) * 6)) | 1)  # b.ne tail
    cap()
    cases({rate: float_step(step) for rate, step in _STEPS.items()})
    emit(0xfc1d0fe8)                              # str d8,[sp,#-0x30]! (original)
    back(0x5d5b34)

    # Both movement initializers zero elapsed (+0x2c4). Keep it in sixths
    # until completion. Duration (+0x2c8) stays in the game's original units;
    # convert it at the comparison and at both interpolation sites.
    # The cursor paths read elapsed only at 0x2a0dd0 and in the high half
    # of the paired loads at 0x2a3a68 and 0x2a3eec. The separate word load
    # at 0x2a3a54 reads the previous tile, not elapsed.
    # Both paths after the comparison at 0x2a0de0 overwrite w9 before use.
    patch(0x2a0dd8, '08050011', 'Adventure map: advance the cursor by fractional 60 Hz ticks')
    units()
    emit(0x0b100108)                              # add w8,w8,w16
    emit(0x0b090529)                              # add w9,w9,w9,lsl #1
    emit(0x531f7929)                              # lsl w9,w9,#1
    back(0x2a0ddc)
    for off in (0x2a3b0c, 0x2a3f90):
        patch(off, '64ca42bd', 'Adventure map: compare elapsed and duration in the same units')
        emit(0xb942ca70)                          # ldr w16,[x19,#0x2c8]
        emit(0x0b100610)                          # add w16,w16,w16,lsl #1
        emit(0x531f7a10)                          # lsl w16,w16,#1
        emit(0x1e270204)                          # fmov s4,w16 (original scvtf follows)
        back(off + 4)


FRAME_STEP = {_MAIN: _timing}
BINDING = [
    {'what': 'Hyrule Warriors: Definitive Edition menu timing', 'now': 'build', 'goal': 'build',
     'purpose': 'frame rate', 'why': 'the UI routines are specific to the reviewed 1.0.1 executable'},
]
