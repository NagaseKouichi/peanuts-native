// Position-independent ARM64 fixture copied into GuestCode's executable image.
// x0: p_clear_buf *, x1: host callback returning this thread's fill value,
// x2: address to clear. This function can call the callback using the Win64 ABI.
.text
.p2align 2
.globl nx_guest_fixture_begin
.globl nx_guest_fixture_end
nx_guest_fixture_begin:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x2, [sp, #16]
    blr x1
    ldp x8, x9, [sp, #16]
    str x9, [x8]
    mov x9, #16
    str x9, [x8, #8]
    stp w0, wzr, [x8, #16]
    ldp x29, x30, [sp], #32
    ret
nx_guest_fixture_end:
