// The loader must link this module and call its initializer before entry.
.text
.p2align 2
module_start:
    ret
    .long 0x1000
provider_init:
    adr x9, current
    mov x10, #43
    str x10, [x9]
    ret
answer:
    mov x1, #33
    svc #0x29
    cbnz x0, no_answer
    cmp x1, #0x1000
    b.ne no_answer
    adr x9, current
    ldr x0, [x9]
    ret
no_answer:
    mov x0, #98
    ret

    .org 0x1000
mod0:
    .ascii "MOD0"
    .long dynamic - mod0
    .long 0, 0, 0, 0, 0
    .org 0x1020
dynamic:
    .quad 5, 0x1130
    .quad 6, 0x1100
    .quad 10, strings_end - strings
    .quad 11, 24
    .quad 12, provider_init - module_start
    .quad 14, provider_name - strings
    .quad 0, 0
    .org 0x1100
    .zero 24
    .long symbol_name - strings
    .byte 0x12, 0
    .short 1
    .quad answer - module_start, 0
    .org 0x1130
strings:
    .byte 0
symbol_name:
    .asciz "answer"
provider_name:
    .asciz "provider"
strings_end:

    .org 0x2000
current:
    .quad 0, 0
