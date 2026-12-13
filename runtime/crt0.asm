; crt0 for ArtISA.  This must be the first word of the image: the VM starts
; executing at PC 0, so whatever `alink.sh` puts first is the entry point.
;
; Two registers are the runtime's to set, and nothing else may write them
; afterwards (FEASIBILITY.md 5.1, 5.2):
;
;   r29  data base -- the low end of RAM's data area
;   r30  stdout port -- slot 0 of the MMIO region (MANUAL.md 8.1)
;
; r31 is seeded one past the end of RAM by the VM, so the stack needs nothing
; here.  There is also no exit status: main's return value is left in r0, which
; is where the state dump shows it.
;
; .bss needs nothing: the VM maps RAM zeroed (artvm/src/memory.rs).  What is
; left is the copy of initialised writable data, which the image holds at
; __data_start and which the program expects at r29.  The emitter places it at
; the end of the image, 8-byte padded, so this is a word loop; a program with
; no writable data gets two adjacent labels and falls straight through.
#include "artisa.ruleset.asm"

__start:
	ldi  r29, #1
	shli r29, #56
	addi r29, #0x10000      ; r29 = 0x0100_0000_0001_0000 (64 KiB into RAM)
	ldi  r30, #2
	shli r30, #56           ; r30 = 0x0200_0000_0000_0000 (stdout)

	ldi  r1, #(__data_start >> 8)
	shli r1, #8
	addi r1, #(__data_start & 0xff)
	ldi  r2, #(__data_end >> 8)
	shli r2, #8
	addi r2, #(__data_end & 0xff)
	mov  r3, r29
.Lcrt0_copy:
	cmp  r4, r1, r2
	jlz  r4, .Lcrt0_more
	jmp  .Lcrt0_done
.Lcrt0_more:
	rmd  r5, [r1], #8        ; post-index: load, then r1 += 8
	wmd  r5, [r3], #8
	jmp  .Lcrt0_copy
.Lcrt0_done:

	jlw  main               ; LR = the address of the hlt below
	hlt
