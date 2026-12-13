; String literal in ROM, label-as-immediate, and a byte-walk loop.
; Expected: Hello, ROM!
#include "artisa.ruleset.asm"

_start:
    ldi r27, #2
    shli r27, #56
    ldi r10, #msg         ; label is a ROM byte offset: an address with tag 0
    jlw puts
    ldi r10, #10
    jlw putchar
    hlt

; puts(const char *s) with s in r10
puts:
    mov r1, r10
.loop:
    rmb r0, [r1], #1
    jez r0, .done
    mov r10, r0
    slr r2                ; save LR around the nested call
    jlw putchar
    llr r2
    jmp .loop
.done:
    rtl

putchar:
    wmb r10, [r27]
    rtl

msg:
    #d "Hello, ROM!"
    #d8 0
