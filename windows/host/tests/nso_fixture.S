// Synthetic module with Switch-style SVC and thread-register instructions.
.text
.p2align 2
    b entry
    .long 0x1000
entry:
    mov x18, #0x42
    msr tpidr_el0, x18
    mrs x3, tpidr_el0
    cmp x3, #0x42
    b.ne failed
    mrs x18, tpidr_el0
    cmp x18, #0x42
    b.ne failed
    mov x9, #0x77
    stp x18, x9, [sp, #-48]!
    mov x18, #0x58
    mov x9, #0
    ldp x18, x9, [sp], #48
    cmp x18, #0x42
    b.ne failed
    cmp x9, #0x77
    b.ne failed
    mrs x4, tpidrro_el0
    cbz x4, failed
    ldr w5, [x4, #0x110]
    cbz w5, failed
    ldr x5, [x4, #0x1f8]
    cbz x5, failed
    // Check a non-x18 write to the virtual register as well.
    mov x5, #0x43
    msr tpidr_el0, x5
    mrs x3, tpidr_el0
    cmp x3, #0x43
    b.ne failed

    mov x1, #0x200000
    svc #1
    cbnz x0, failed
    mov x11, x1
    mov x2, x1
    mov x0, x1
    svc #6
    cbnz x0, failed
    ldr x3, [x11]
    cmp x3, x11
    b.ne failed
    ldr w3, [x11, #0x10]
    cmp w3, #5
    b.ne failed
    ldr w3, [x11, #0x18]
    cmp w3, #3
    b.ne failed
    mov x0, x11
    mov x1, #0x1000
    mov x2, #1
    svc #2
    cbnz x0, failed
    // Address validation must see the new heap protection immediately.
    mov x0, x11
    mov w1, #0
    mov w3, #-1
    svc #0x35
    cbnz x0, failed
    mov x0, x11
    mov w1, #1
    mov w2, #0
    mov w3, #-1
    svc #0x35
    mov w4, #0xcc01
    cmp w0, w4
    b.ne failed
    mov x0, x11
    mov x1, #0x1000
    mov x2, #0x10
    mov x3, #0x10
    svc #3
    cbnz x0, failed
    sub sp, sp, #48
    mov x0, sp
    mov x2, x11
    svc #6
    ldr w4, [sp, #0x14]
    ldr w3, [sp, #0x18]
    add sp, sp, #48
    cbnz x0, failed
    cmp w3, #1
    b.ne failed
    cmp w4, #0x10
    b.ne failed
    mov x0, x11
    mov x1, #0x1000
    mov x2, #3
    svc #2
    cbz x0, failed
    mov x0, x11
    mov x1, #0x1000
    mov x2, #0x10
    mov x3, #0
    svc #3
    cbnz x0, failed
    mov x0, x11
    mov x1, #0x1000
    mov x2, #3
    svc #2
    cbnz x0, failed
    mov x0, x11
    add x2, x11, #0x200, lsl #12
    svc #6
    cbnz x0, failed
    ldr w3, [x11, #0x10]
    cbnz w3, failed
    mov x0, x11
    mov x2, #0
    svc #6
    cbnz x0, failed
    ldr x3, [x11]
    cbnz x3, failed
    ldr x3, [x11, #8]
    cbz x3, failed

    mov w1, #0xffff8000
    svc #0x25
    cbnz x0, failed
    mrs x4, tpidrro_el0
    ldr w5, [x4, #0x110]
    cmp w1, w5
    b.ne failed

    mrs x9, cntpct_el0
    mrs x18, cntpct_el0
    mov x10, x18
    cmp x10, x9
    b.lo failed
    mov x0, #10000
    svc #0xb
    svc #0x1e
    cmp x0, x9
    b.lo failed
    mov x1, #33
    svc #0x29
    cbnz x0, failed
    cmp x1, #0x1000
    b.ne failed

    // Register with sm: over CMIF, then obtain a Settings session over TIPC.
    adr x1, sm_port
    svc #0x1f
    cbnz x0, failed
    mov x14, x1
    mrs x13, tpidrro_el0
    mov w0, #4
    mov w1, #9
    movk w1, #0x8000, lsl #16
    stp w0, w1, [x13]
    mov w1, #1
    str w1, [x13, #8]
    mov w12, #0x4653
    movk w12, #0x4943, lsl #16
    stp w12, wzr, [x13, #32]
    stp xzr, xzr, [x13, #40]
    mov x0, x14
    svc #0x21
    cbnz x0, failed
    ldr w1, [x13, #24]
    cbnz w1, failed
    mov w0, #17
    mov w1, #2
    stp w0, w1, [x13]
    mov w1, #0x6573
    movk w1, #0x74, lsl #16
    stp w1, wzr, [x13, #8]
    mov x0, x14
    svc #0x21
    cbnz x0, failed
    ldr w1, [x13, #16]
    cbnz w1, failed
    ldr w15, [x13, #12]
    cbz w15, failed

    // CMIF control messages use the same session as regular requests.
    mov w0, #7
    mov w1, #8
    stp w0, w1, [x13]
    stp w12, wzr, [x13, #16]
    mov w1, #3
    stp w1, wzr, [x13, #24]
    mov x0, x15
    svc #0x21
    cbnz x0, failed
    ldr w1, [x13, #24]
    cbnz w1, failed
    ldrh w1, [x13, #32]
    cbnz w1, failed

    // set:GetLanguageCode returns the active host locale in the reply.
    mov w0, #4
    mov w1, #6
    stp w0, w1, [x13]
    stp w12, wzr, [x13, #16]
    mov w1, #7
    stp wzr, w1, [x13, #24]
    mov x0, x15
    svc #0x21
    cbnz x0, failed
    ldp w1, w2, [x13, #24]
    cbnz w1, failed
    cmp w2, #7
    b.ne failed
    ldr x1, [x13, #32]
    cbz x1, failed
    mov x0, x15
    svc #0x16
    cbnz x0, failed
    mov x0, x15
    svc #0x21
    mov w1, #0xe401
    cmp w0, w1
    b.ne failed
    mov x0, x14
    svc #0x16
    cbnz x0, failed

    // A guarded stack borrow hides its source and writes back updated bytes.
    mov x1, #14
    svc #0x29
    cbnz x0, failed
    mov x12, x1
    add x13, x11, #0x1000
    mov w4, #0x1234
    str w4, [x13]
    mov x0, x12
    mov x1, x13
    mov x2, #0x1000
    svc #4
    cbnz x0, failed
    mov x0, x13
    mov w1, #0
    mov w3, #-1
    svc #0x35
    mov w4, #0xcc01
    cmp w0, w4
    b.ne failed
    ldr w4, [x12]
    mov w5, #0x1234
    cmp w4, w5
    b.ne failed
    mov w4, #0x5678
    str w4, [x12]
    mov x0, x12
    mov x1, x13
    mov x2, #0x1000
    svc #5
    cbnz x0, failed
    mov x0, x13
    mov w1, #0
    mov w3, #-1
    svc #0x35
    cbnz x0, failed
    ldr w4, [x13]
    mov w5, #0x5678
    cmp w4, w5
    b.ne failed

    // Submit a worker, wait for its exit and read its TLS-derived result.
    mov w4, #0x1000
    stp wzr, w4, [x13]
    str wzr, [x13, #8]
    adr x1, worker
    mov x2, x13
    add x3, x11, #0x200, lsl #12
    mov w4, #44
    mov w5, #0
    svc #8
    cbnz x0, failed
    mov w14, w1
    mov w0, w14
    svc #9
    cbnz x0, failed
    // Leave the mutex and wait until the worker signals while holding it.
    // A successful wait hands ownership back to this thread.
    add x0, x13, #4
    add x1, x13, #8
    mov w2, #0x1000
    movz x3, #0x7735, lsl #16  // About two seconds in nanoseconds.
    svc #0x1c
    cbnz x0, failed
    ldp w4, w5, [x13, #4]
    cmp w4, #0x1000
    b.ne failed
    cbnz w5, failed
    add x0, x13, #4
    svc #0x1b
    cbnz x0, failed
    sub sp, sp, #16
    str w14, [sp]
    mov x1, sp
    mov w2, #1
    mov x3, #-1
    svc #0x18
    add sp, sp, #16
    cbnz x0, failed
    ldr w4, [x13]
    cmp w4, #0x52
    b.ne failed
    mov w0, w14
    svc #0x16
    cbnz x0, failed
    // Address arbiters use a different wait queue from SDK mutexes.
    mov w4, #1
    str w4, [x13, #12]
    add x0, x13, #12
    mov w1, #2
    mov w2, #1
    mov x3, #0
    svc #0x34
    mov w4, #0xea01
    cmp w0, w4
    b.ne failed
    add x0, x13, #12
    mov w1, #2
    mov w2, #1
    mov w3, #-1
    svc #0x35
    cbnz x0, failed
    ldr w4, [x13, #12]
    cmp w4, #2
    b.ne failed

    adr x9, relocated
    ldr x9, [x9]
    adr x10, value
    cmp x9, x10
    b.ne failed
    ldr x0, [x9]
#ifdef NSO_IMPORT_TEST
    cmp x0, #42
    b.ne failed
    adr x9, imported
    ldr x9, [x9]
    stp x29, x30, [sp, #-16]!
    blr x9
    ldp x29, x30, [sp], #16
#endif
    ret
failed:
    mov x0, #99
    ret

worker:
    mov x9, x0
    add x10, x9, #8
    add x11, x9, #4
wait_for_key:
    ldar w4, [x10]
    cbz w4, wait_for_key
take_mutex:
    ldaxr w4, [x11]
    cbnz w4, take_mutex
    mov w4, #0x1001
    stlxr w5, w4, [x11]
    cbnz w5, take_mutex
    mov x0, x10
    mov w1, #1
    svc #0x1d
    mov x0, x11
    svc #0x1b
    mrs x1, tpidrro_el0
    ldr w2, [x1, #0x110]
    str w2, [x9]
    svc #0xa

    .org 0x1000
mod0:
    .ascii "MOD0"
    .long dynamic - mod0
    .long 0, 0, 0, 0, 0
    .org 0x1020
dynamic:
    .quad 7, 0x1100   // DT_RELA
#ifdef NSO_IMPORT_TEST
    .quad 8, 48
    .quad 1, provider_name - strings
    .quad 5, 0x11b0
    .quad 6, 0x1180
    .quad 10, strings_end - strings
    .quad 11, 24
#else
    .quad 8, 24       // DT_RELASZ
#endif
    .quad 9, 24       // DT_RELAENT
    .quad 0, 0
    .org 0x1100
    .quad 0x2000, 1027, 0x2008
#ifdef NSO_IMPORT_TEST
    .quad 0x2010, 0x100000401, 0 // R_AARCH64_GLOB_DAT, symbol 1
    .org 0x1180
    .zero 24
    .long symbol_name - strings
    .byte 0x12, 0
    .short 0
    .quad 0, 0
    .org 0x11b0
strings:
    .byte 0
symbol_name:
    .asciz "answer"
provider_name:
    .asciz "provider"
strings_end:
#endif
sm_port:
    .asciz "sm:"
    .org 0x2000
relocated:
    .quad 0
value:
    .quad 42
#ifdef NSO_IMPORT_TEST
imported:
    .quad 0
#endif
