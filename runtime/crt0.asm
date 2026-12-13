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
; .bss zeroing and the copy of initialised globals belong here too, once the
; data model (QBE_HANDOFF.md 9.3) decides what a global is.
#include "artisa.ruleset.asm"

__start:
	ldi  r29, #1
	shli r29, #56
	addi r29, #0x10000      ; r29 = 0x0100_0000_0001_0000 (64 KiB into RAM)
	ldi  r30, #2
	shli r30, #56           ; r30 = 0x0200_0000_0000_0000 (stdout)
	jlw  main               ; LR = the address of the hlt below
	hlt
