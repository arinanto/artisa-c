; SPDX-License-Identifier: MPL-2.0
;
; Feasibility check for the ONE thing with no ISA support: ordering comparison.
; No compare instruction, no carry flag, so `sub` + `jlz` is wrong at the sign
; boundary. These two helper routines are the sequences a compiler would emit
; (inline or as calls). Prints A..F while every check passes; prints '!' and
; halts on the first failure.
;
; Expected: ABCDEF

#include "artisa.ruleset.asm"

_start:
    ldi r27, #2
    shli r27, #56

    ; A: signed  i64::MIN < 1  -> true
    ldi r0, #1
    shli r0, #63
    ldi r1, #1
    jlw lt_s
    jez r0, fail_A
    ldi r10, #65
    jlw putchar

    ; B: signed  1 < i64::MIN  -> false
    ldi r0, #1
    ldi r1, #1
    shli r1, #63
    jlw lt_s
    jnz r0, fail_B
    ldi r10, #66
    jlw putchar

    ; C: signed  -5 < -1  -> true
    ldi r0, #-5
    ldi r1, #-1
    jlw lt_s
    jez r0, fail_C
    ldi r10, #67
    jlw putchar

    ; D: signed  -1 < -5  -> false
    ldi r0, #-1
    ldi r1, #-5
    jlw lt_s
    jnz r0, fail_D
    ldi r10, #68
    jlw putchar

    ; E: unsigned 0 < 0x8000_0000_0000_0001 -> true
    ldi r0, #0
    ldi r1, #1
    shli r1, #63
    addi r1, #1
    jlw lt_u
    jez r0, fail_E
    ldi r10, #69
    jlw putchar

    ; F: unsigned 0x8000_0000_0000_0001 < 0 -> false
    ldi r0, #1
    shli r0, #63
    addi r0, #1
    ldi r1, #0
    jlw lt_u
    jnz r0, fail_F
    ldi r10, #70
    jlw putchar

    ldi r10, #10
    jlw putchar
    hlt

; r0 = (r0 < r1) signed, result all-ones (true) or 0 (false) in r0.
lt_s:
    mov r2, r0
    xor r2, r1
    shrsi r2, #63            ; r2 = signs differ
    mov r3, r0
    sub r3, r1
    shrsi r3, #63            ; r3 = sign(a - b)
    mov r4, r0
    shrsi r4, #63            ; r4 = sign(a)
    jez r2, .s_same
    mov r3, r4
.s_same:
    mov r0, r3
    rtl

; r0 = (r0 < r1) unsigned, result all-ones or 0 in r0.
lt_u:
    mov r2, r0
    xor r2, r1
    shrsi r2, #63
    mov r3, r0
    sub r3, r1
    shrsi r3, #63
    mov r4, r0
    shrsi r4, #63
    not r4                   ; when sign bits differ, unsigned < means a's sign is 0
    jez r2, .u_same
    mov r3, r4
.u_same:
    mov r0, r3
    rtl

putchar:
    wmb r10, [r27]
    rtl

fail_A:
    ldi r10, #65
    jmp fail
fail_B:
    ldi r10, #66
    jmp fail
fail_C:
    ldi r10, #67
    jmp fail
fail_D:
    ldi r10, #68
    jmp fail
fail_E:
    ldi r10, #69
    jmp fail
fail_F:
    ldi r10, #70
    jmp fail
fail:
    mov r30, r10
    ldi r10, #33             ; '!'
    jlw putchar
    hlt
