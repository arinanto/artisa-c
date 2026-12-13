; libc-min for ArtISA -- hand-written until C can express these.
;
; Every routine here obeys the cproc calling convention (FEASIBILITY.md 5.2):
; arguments in r10-r15, result in r0, r0-r15 caller-saved, r16-r28 callee-saved,
; r29/r30/r31 read but never written.  None of them calls anything, so none
; needs to save LR.
;
; Only what is needed to print.  `strlen`, `memcpy` and `memset` are just as
; easy but nothing needs them yet.
#include "artisa.ruleset.asm"

; int putchar(int c)
; The stdout device prints the *low byte* of any store to it, so one store is
; the whole routine.  C returns the character written, so r0 = the argument.
putchar:
	wmb  r10, [r30]
	mov  r0, r10
	rtl

; int puts(const char *s)
; Byte at a time, no buffering, and a newline at the end so the tests are one
; line each.  This is the first routine that walks ROM data, so it is also the
; first thing that exercises the emitter's data output end to end.
puts:
	mov  r1, r10
.Lputs_loop:
	rmb  r2, [r1]
	jez  r2, .Lputs_done
	wmb  r2, [r30]
	addi r1, #1
	jmp  .Lputs_loop
.Lputs_done:
	ldi  r2, #10            ; '\n'
	wmb  r2, [r30]
	zero r0
	rtl

; void print_int(long v)
; v in decimal, no newline.  No buffer and no data section: find the largest
; power of ten not above v, then one division per digit, which yields the
; quotient and the remainder in a single instruction (the second result goes
; to rs2).  It is the *unsigned* div: after the sign is taken off, i64::MIN is
; 9223372036854775808 as unsigned and "correct as unsigned" is the whole trick,
; so the same code prints every 64-bit value.
;
;   r1  v (unsigned from here on, so i64::MIN prints as 9223372036854775808)
;   r2  the current power of ten
;   r3  p * 10, while searching
;   r4  the comparison result, then the quotient
;   r5  the remainder
print_int:
	mov  r1, r10
	jgz  r1, .Lpi_findp    ; positive: already the magnitude
	jnz  r1, .Lpi_neg
	ldi  r2, #48            ; v == 0: print '0' and stop, before the search
	wmb  r2, [r30]
	rtl
.Lpi_neg:
	ldi  r2, #45            ; '-'
	wmb  r2, [r30]
	sub  r3, r3             ; r3 = 0
	sub  r3, r1             ; r3 = -v (wraps for i64::MIN, which is why the
	mov  r1, r3             ; digits below treat it as unsigned)
.Lpi_findp:
	ldi  r2, #1
.Lpi_bigger:
	mov  r3, r2
	muli r3, #10
	cmp  r4, r3, r1         ; unsigned: is p * 10 above v?
	jgz  r4, .Lpi_digits
	mov  r2, r3
	jmp  .Lpi_bigger
.Lpi_digits:
	mov  r4, r1             ; div reads the dividend from rd
	div  r4, r2, r5         ; unsigned: r4 = v / p, r5 = v % p, p untouched
	addi r4, #48
	wmb  r4, [r30]
	mov  r1, r5
	divi r2, #10
	jnz  r2, .Lpi_digits
	rtl
