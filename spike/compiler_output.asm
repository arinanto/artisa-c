; SPDX-License-Identifier: MPL-2.0
;
; SPIKE, not a compiler: this is the shape a naive C->ArtISA code generator
; would emit, written by hand so the feasibility claims can be checked on the
; real VM before any compiler exists.
;
; C source this is "compiled" from:
;
;     long g;
;
;     long sum(long n) {
;         long s = 0;
;         long i = 1;
;         while (!(n < i)) {   /* i <= n */
;             s = s + i;
;             i = i + 1;
;         }
;         return s;
;     }
;
;     void print_int(long n) {
;         if (n < 0) { putchar('-'); n = -n; }
;         if (n >= 10) print_int(n / 10);
;         putchar('0' + n % 10);
;     }
;
;     int main(void) {
;         g = sum(10);
;         print_int(g);
;         putchar('\n');
;         return 0;
;     }
;
; Expected output: 55 followed by a newline.
;
; The point of the spike is the four things a compiler cannot avoid:
;   1. A calling convention and a frame (r31 stack, LR pushed to memory).
;   2. Signed comparison with no compare instruction, correct at the sign
;      boundary (the nine-instruction sequence below).
;   3. Division/remainder, which only `divs rd, rs1, rs2` provides.
;   4. Code in ROM, writable globals in RAM, strings/constants in ROM.

#include "artisa.ruleset.asm"

; ---------------------------------------------------------------------------
; crt0. Everything below is what a runtime object would contain.
; Register conventions used by this spike (an ABI, not an ISA feature):
;   r0        return value / expression scratch
;   r1-r6     expression and comparison scratch (caller-saved)
;   r10-r15   arguments (caller-saved)
;   r27       stdout port        (callee-saved by convention)
;   r28       global data base   (callee-saved by convention)
;   r31       stack pointer      (callee-saved, grows down, 8-byte aligned)
; ---------------------------------------------------------------------------
_start:
    ; r27 = 0x0200_0000_0000_0000, the stdout character port.
    ldi r27, #2
    shli r27, #56

    ; r28 = 0x0100_0000_0001_0000, the writable data segment in RAM.
    ; (ROM labels are tag 0 and cannot be used as RAM addresses.)
    ldi r28, #1
    shli r28, #56
    addi r28, #0x10000

    ; Zero .bss: the one global, `g`.
    ldi r0, #0
    wmd r0, [r28, #0]

    jlw main
    hlt

; ---------------------------------------------------------------------------
; Runtime: putchar(int c). Leaf, so it does not touch LR or the stack.
; ---------------------------------------------------------------------------
putchar:
    wmb r10, [r27]
    rtl

; ---------------------------------------------------------------------------
; Runtime: print_int(long n). Recursive, which is deliberate: it exercises the
; LR save/restore and a real frame.
; ---------------------------------------------------------------------------
print_int:
    wlr [r31, #-8]!          ; push LR
    subi r31, #8             ; frame: n at [r31, #0]
    wmd r10, [r31, #0]

    ; --- if (n < 0) ---
    rmd r0, [r31, #0]        ; a = n
    ldi r1, #0               ; b = 0
    ; signed a < b  -> r0 = -1/0  (see the comment block at the end)
    mov r2, r0
    xor r2, r1
    shrsi r2, #63            ; r2 = -1 when signs differ
    mov r3, r0
    sub r3, r1
    shrsi r3, #63            ; r3 = sign(a - b)
    mov r4, r0
    shrsi r4, #63            ; r4 = sign(a)
    jez r2, .pi_same_sign1
    mov r3, r4
.pi_same_sign1:
    jez r3, .pi_skip_neg

    ldi r10, #45             ; '-'
    jlw putchar
    rmd r0, [r31, #0]
    zero r1
    sub r1, r0               ; r1 = -n
    wmd r1, [r31, #0]

.pi_skip_neg:
    ; --- if (n >= 10), i.e. !(n < 10) ---
    rmd r0, [r31, #0]
    ldi r1, #10
    mov r2, r0
    xor r2, r1
    shrsi r2, #63
    mov r3, r0
    sub r3, r1
    shrsi r3, #63
    mov r4, r0
    shrsi r4, #63
    jez r2, .pi_same_sign2
    mov r3, r4
.pi_same_sign2:
    jnz r3, .pi_less10       ; n < 10: no recursion

    ; n / 10 in r0, n % 10 in r2; divs is rd/rs1 with the remainder in rs2.
    rmd r0, [r31, #0]
    ldi r1, #10
    divs r0, r1, r2
    wmd r2, [r31, #0]        ; the frame slot now holds the remainder
    mov r10, r0
    jlw print_int

.pi_less10:
    rmd r2, [r31, #0]
    addi r2, #48             ; '0' + digit
    mov r10, r2
    jlw putchar

    addi r31, #8
    rlr [r31], #8            ; pop LR
    rtl

; ---------------------------------------------------------------------------
; long sum(long n)
; ---------------------------------------------------------------------------
sum:
    wlr [r31, #-8]!
    subi r31, #24            ; frame: n @0, s @8, i @16
    wmd r10, [r31, #0]

    ldi r0, #0
    wmd r0, [r31, #8]        ; s = 0
    ldi r0, #1
    wmd r0, [r31, #16]       ; i = 1

.sum_loop:
    ; exit when n < i  (i.e. i > n); same nine-instruction signed compare.
    rmd r0, [r31, #0]        ; a = n
    rmd r1, [r31, #16]       ; b = i
    mov r2, r0
    xor r2, r1
    shrsi r2, #63
    mov r3, r0
    sub r3, r1
    shrsi r3, #63
    mov r4, r0
    shrsi r4, #63
    jez r2, .sum_same_sign
    mov r3, r4
.sum_same_sign:
    jnz r3, .sum_done

    ; s = s + i
    rmd r0, [r31, #8]
    rmd r1, [r31, #16]
    add r0, r1
    wmd r0, [r31, #8]

    ; i = i + 1
    rmd r0, [r31, #16]
    addi r0, #1
    wmd r0, [r31, #16]
    jmp .sum_loop

.sum_done:
    rmd r0, [r31, #8]
    addi r31, #24
    rlr [r31], #8
    rtl

; ---------------------------------------------------------------------------
; int main(void)
; ---------------------------------------------------------------------------
main:
    wlr [r31, #-8]!

    ldi r10, #10
    jlw sum
    wmd r0, [r28, #0]        ; g = sum(10)

    rmd r10, [r28, #0]
    jlw print_int

    ldi r10, #10
    jlw putchar

    ldi r0, #0
    rlr [r31], #8
    rtl

; ---------------------------------------------------------------------------
; Why the comparison is nine instructions.
;
; ArtISA has no compare and no carry/borrow flag. `sub` + `jlz` is exact for
; equality but wrong for ordering when the true difference crosses the sign
; bit (i64::MIN vs 1, or unsigned 0 vs 0x8000_0000_0000_0001 both wrap to a
; positive difference). The sequence above is the standard overflow-aware
; comparison:
;
;     if sign(a) != sign(b):  a < b  ==  sign(a)      (a is negative)
;     else:                   a < b  ==  sign(a - b)  (no overflow is possible)
;
; `shrsi rX, #63` turns the sign bit into all-ones/all-zeros, so the result is
; directly usable as a branch condition, and `and` with 1 would materialise a
; C 0/1. Unsigned `<` is the same shape with the two consequences swapped:
; when the sign bits differ, a < b unsigned iff sign(a) == 0.
; ---------------------------------------------------------------------------
