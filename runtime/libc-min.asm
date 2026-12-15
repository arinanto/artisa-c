; libc-min for ArtISA -- hand-written until C can express these.
;
; Every routine here obeys the cproc calling convention (FEASIBILITY.md 5.2):
; arguments in r10-r15, result in r0, r0-r15 caller-saved, r16-r28 callee-saved,
; r29/r30/r31 read but never written.  None of them calls anything, so none
; needs to save LR.
;
; Printing plus a minimal allocator.  `strlen`, `memcpy` and `memset` are just
; as easy but nothing needs them yet.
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

; void *malloc(unsigned long n)
; void free(void *p)
;
; First-fit free list over the RAM between the end of writable data and the
; stack.  No OS and one program per image, so the allocator keeps its own state
; at the first 16-byte-aligned address after the `.data` blob: [magic, head,
; limit, unused].  That is RAM the program cannot name (it sits past
; `__data_end`) and RAM boots zeroed, so no crt0 hook is needed.
;
; Blocks are 16-byte aligned with a two-word header:
;   [0] size in bytes, including this header, low bit = 1 when allocated
;   [8] next free block while free (unused while allocated)
; The payload follows at block + 16.  16-byte alignment satisfies the VM's
; 8-byte rule for `rmd`/`wmd` and costs at most 15 bytes per block.  The free
; list is kept sorted by address, and free() coalesces with both neighbours.
;
; The heap grows up from `__data_end` and is capped 64 KiB below the stack
; pointer at first allocation.  RAM has no guard, so a program whose stack
; later grows past that reserve can still collide with the heap.
;
; Only r0-r9 are touched (all caller-saved); these are leaves, so LR is not
; saved.  malloc(0) returns 0; free(0) does nothing.
malloc:
	jez  r10, .Lmal_null
	; r1 = H, the allocator state address just past writable data
	ldi  r1, #(__data_end - __data_start)
	add  r1, r29
	addi r1, #15
	andi r1, #-16
	; initialise lazily: RAM boots zeroed, so a zero magic means fresh
	rmd  r2, [r1]
	ldi  r3, #0x5A5A
	cmp  r4, r2, r3
	jnz  r4, .Lmal_init
	jmp  .Lmal_ready
.Lmal_init:
	wmd  r3, [r1]            ; magic
	mov  r2, r1
	addi r2, #32             ; first free block is after the 32-byte state
	wmd  r2, [r1, #8]        ; head = H + 32
	ldi  r4, #0x10000        ; reserve 64 KiB for the stack
	mov  r5, r31
	sub  r5, r4
	andi r5, #-16            ; limit = align16down(r31 - reserve)
	wmd  r5, [r1, #16]
	mov  r6, r2
	mov  r7, r5
	sub  r7, r6              ; whole remaining heap is one free block
	wmd  r7, [r6]
	ldi  r8, #0
	wmd  r8, [r6, #8]
.Lmal_ready:
	; need = align16(n) + 16; minimum block is 32 bytes
	mov  r2, r10
	addi r2, #15
	andi r2, #-16
	addi r2, #16
	; walk the sorted free list; r3 = prev, r4 = current
	ldi  r3, #0
	rmd  r4, [r1, #8]
.Lmal_loop:
	jez  r4, .Lmal_null
	rmd  r5, [r4]            ; block size (free, low bit clear)
	cmp  r6, r5, r2
	jlz  r6, .Lmal_next      ; too small: try the next free block
	mov  r7, r5
	sub  r7, r2              ; remainder after satisfying the request
	ldi  r8, #32             ; keep a leftover only if it fits a block
	cmp  r9, r7, r8
	jlz  r9, .Lmal_whole
	; split: q = p + need becomes the free block in p's place
	mov  r6, r4
	add  r6, r2
	wmd  r7, [r6]            ; q.size = remainder (free)
	rmd  r8, [r4, #8]
	wmd  r8, [r6, #8]        ; q.next = p.next
	jez  r3, .Lmal_split_head
	wmd  r6, [r3, #8]        ; prev.next = q
	jmp  .Lmal_split_done
.Lmal_split_head:
	wmd  r6, [r1, #8]        ; head = q
.Lmal_split_done:
	ori  r2, #1
	wmd  r2, [r4]            ; p.size = need | 1
	mov  r0, r4
	addi r0, #16             ; payload
	rtl
.Lmal_whole:
	; take the whole block off the list
	rmd  r8, [r4, #8]
	jez  r3, .Lmal_whole_head
	wmd  r8, [r3, #8]        ; prev.next = p.next
	jmp  .Lmal_whole_done
.Lmal_whole_head:
	wmd  r8, [r1, #8]        ; head = p.next
.Lmal_whole_done:
	ori  r5, #1
	wmd  r5, [r4]            ; p.size = size | 1
	mov  r0, r4
	addi r0, #16
	rtl
.Lmal_next:
	mov  r3, r4
	rmd  r4, [r4, #8]
	jmp  .Lmal_loop
.Lmal_null:
	ldi  r0, #0
	rtl

free:
	jez  r10, .Lfre_done
	mov  r2, r10
	addi r2, #-16            ; b = header
	rmd  r1, [r2]
	andi r1, #-2             ; bsize = size with the used bit cleared
	; r3 = H (same address malloc uses)
	ldi  r3, #(__data_end - __data_start)
	add  r3, r29
	addi r3, #15
	andi r3, #-16
	; find the first free block above b; r4 = prev, r5 = current
	ldi  r4, #0
	rmd  r5, [r3, #8]
.Lfre_scan:
	jez  r5, .Lfre_found
	cmp  r6, r5, r2
	jgz  r6, .Lfre_found      ; curr > b: insert before curr
	mov  r4, r5
	rmd  r5, [r5, #8]
	jmp  .Lfre_scan
.Lfre_found:
	; merge with prev when adjacent
	jez  r4, .Lfre_insert
	rmd  r6, [r4]
	andi r6, #-2             ; prev size
	mov  r7, r4
	add  r7, r6              ; prev + prev_size
	cmp  r8, r7, r2
	jnz  r8, .Lfre_insert
	add  r6, r1              ; prev_size + bsize
	mov  r2, r4              ; merged block is prev
	mov  r1, r6
	jmp  .Lfre_merge_next
.Lfre_insert:
	wmd  r5, [r2, #8]        ; b.next = curr
	wmd  r1, [r2]            ; b.size = bsize (free)
	jez  r4, .Lfre_head
	wmd  r2, [r4, #8]        ; prev.next = b
	jmp  .Lfre_merge_next
.Lfre_head:
	wmd  r2, [r3, #8]        ; head = b
.Lfre_merge_next:
	; merge with curr when adjacent
	jez  r5, .Lfre_write
	mov  r6, r2
	add  r6, r1              ; b + bsize
	cmp  r7, r6, r5
	jnz  r7, .Lfre_write
	rmd  r8, [r5]
	andi r8, #-2             ; curr size
	add  r1, r8
	rmd  r9, [r5, #8]
	wmd  r9, [r2, #8]        ; b.next = curr.next
.Lfre_write:
	wmd  r1, [r2]            ; final size of the (possibly merged) block
.Lfre_done:
	rtl
