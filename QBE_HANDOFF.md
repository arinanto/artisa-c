# QBE `artisa` backend — handoff

Where the QBE backend stands, and what to do next in order. Written
12-12-2026, after the target skeleton was committed; revised the same evening,
after ABI lowering, selection and emission landed and the verification ladder
passes to rung 5.

Companion documents: `QBE_README.md` (the backend itself, decision by
decision), `ISA_PROPOSAL.md` (the ISA changes, landed), `BACKENDS.md` (why
QBE + cproc), `FEASIBILITY.md` (the runtime, memory map and ABI).
Tests live in `qbe-tests/` (see its README).

---

## 1. State

| Item | Value |
| ---- | ----- |
| `qbe/` branch | `artisa`, at `89c4e64`, off tag `v1.3` (`c081897`) |
| `qbe/` working tree | clean, and a submodule of `../artisa-c/` |
| `qbe/` remotes | `origin` = `git@github.com:arinanto/qbe.git`, `upstream` = `git://c9x.me/qbe.git` |
| `cproc/` branch | `artisa` at `4f60af1` (target + data sections), also a submodule of `../artisa-c/` |
| Pushed | `qbe/artisa` at `bbf888f` (ABI, selection, emission, return-copy fix, data emission); `89c4e64` (RAM placement) is local |
| Builds | clean, no warnings (`make` in `qbe/`) |
| Generates | `qbe -t artisa` emits Assembly text that `artvm asm` accepts, data included |
| Tests | 28/28 in `qbe-tests/` (ladder rungs 1–5 plus 23 targeted cases) |

`qbe -h` still lists the target last:

```
$ ./qbe -h | tail -2
  -t <target> generate for a target among:
    amd64_sysv (default), amd64_apple, amd64_win, arm64, arm64_apple, rv64, artisa
```

## 2. What is in `qbe/artisa/`

| File | State |
| ---- | ----- |
| `all.h` | **Done.** Register enum, `NGPR`=32, `NGPS`=16, `NCSR`=12, `RSCR`=r28, declarations. |
| `targ.c` | **Done.** `T_artisa`, `artisa_rsave[]` (r0–r15), `artisa_csave[]` (r16–r27), `RGLOB` = r28\|r29\|r30\|r31, three `MAKESURE`s. |
| `abi.c` | **Done.** `retregs`/`argregs`/`memargs`, `selpar`/`selret`/`selcall`, `artisa_abi`. |
| `isel.c` | **Done.** `fixarg` (constants materialised, slots, `w`→`l` widening), `selcmp`, slot assignment for constant `alloc`. |
| `emit.c` | **Done.** Prologue/epilogue, frame, constant materialisation, memory operands, the two-address conversion, jumps, address materialisation, data emission; `artisa_emitfin` flushes the writable-data blob. |

Changes outside `artisa/`:

| File | Why |
| ---- | --- |
| `all.h` | `Target.ascmt[2][4]`: comment delimiters, because customasm has no `/* */`. |
| `all.h` | `Target.emitdat`: optional, so the artisa backend can emit customasm data directives instead of GAS. |
| `main.c` | `emitcom()` uses `ascmt`; `data()` calls `T.emitdat` when set. Both default to the old path. |
| `Makefile` | `ARTISAOBJ`, appended to `OBJ`. |

`QBE_README.md` is the reference for all of it, decision by decision.

## 3. Decisions — frozen, and one correction

- **Register file** (`FEASIBILITY.md` §5.2): `r0` return, `r1`–`r9` scratch,
  `r10`–`r15` args 1–6, `r16`–`r27` callee-save, `r28` emitter scratch,
  `r29` data base, `r30` stdout, `r31` sp.
- **`ngpr` = 32 — the old "29, not 32" note was wrong.** `rega.c:95` asserts
  that every register in a block's live-in set lies inside
  `[gpr0, gpr0+ngpr)`, and the live-in set of the first block *is* `rglob`, so
  a register named in `rglob` but above `ngpr` aborts the allocator
  (`radd: invalid register`). What keeps those registers out of the allocator
  is `rglob` itself: `ralloctry()` will not hand out a register already in the
  block's live mask, and `spill()` treats every `rglob` register as live. This
  is why rv64 uses `NGPR = RA - T0 + 1` and arm64 `NGPR = SP - R0 + 1` — both
  span their whole file. `MAKESURE(rglob_in_range)` in `targ.c` now enforces
  it.
- **`r28` is the emitter's scratch, and it is in `rglob`.** `mul`/`muls`/`div`/
  `divs` write a second result into `rs2`, which therefore cannot be a live
  register; `FEASIBILITY.md` §5.2 anticipates taking one from the top of the
  range "and lower ngpr to match", which is impossible for the reason above,
  so it is protected by `rglob` instead. It holds no value across an
  instruction — "reserved", not "live" — but the mechanism is the same.
- **`int` is 32-bit and stored sign-extended.** ArtISA has no 32-bit ALU, so
  `Kw` values keep the sign extension of their low 32 bits in the 64-bit
  register. That makes `cmps` the signed 32-bit compare, `cmp` the unsigned one
  (sign extension is monotone in unsigned order), and `jez`/`jnz` exact. The
  emitter re-establishes it with `sxtw` (two words) after add, sub, mul, shl,
  shr and unsigned division; and/or/xor/neg/divs and the narrow loads preserve
  it. A logical `shr` of a `w` value needs `uxtw` *before* the shift for the
  same reason.
- **A slot is 8 bytes of frame even when QBE counts it in 4-byte units**, so
  every access is 8-aligned (the ISA traps a misaligned 8-byte access).
- **No floats** (`nfpr` = 0), **6 arguments maximum**, and no structs by value,
  no varargs, no env pointer, no dynamic allocation: each dies with a message
  instead of being silently mis-mapped.
- **`#include "artisa.ruleset.asm"` is emitted once, at the top**, and function
  comments use `;` (via `Target.ascmt`) instead of `/* */`.

## 4. Next work, in order

### Done

Steps 1–3 of the previous revision, and ladder rungs 1–5 of step 4:

| # | Test | Result |
| - | ---- | ------ |
| 1 | `function w $f() { ret 42 }` | `r0 = 42` |
| 2 | `add`, `sub`, `copy` | 42 |
| 3 | `alloc` + `store`/`load` | 42 |
| 4 | params + `call` | 42 |
| 5 | `cslew` + `jnz` loop | 55 |

Cross-checked against the amd64 backend on the host over 25 cases
(`qbe-tests/`), including spilling, callee-saves, frames past 2 KiB, signed and
unsigned division and comparison in both classes, constant materialisation at
35+ values, indirect calls and recursion.

### Next: rung 6, cproc end to end

Rung 6 (`count(10)` prints `55`) needs the cproc side (§7) *and* the runtime
(§8): `crt0`, `putchar`, and a concatenation step. Do it in this order:

1. **cproc: one target entry + one driver branch** (§7). Nothing else in
   cproc changes; `config.h` is the open decision (§9.2).
2. **crt0** — assembly, must be the first word of the image: `r31` is seeded by
   the VM, set `r29` (data base) and `r30` (stdout), zero `.bss`, `jlw main`,
   `hlt`.
3. **`putchar` + `print_int`** in assembly first (they bootstrap the C
   versions), then `count()` in C.
4. **The concatenation step** — the "linker": prepend crt0, append the runtime,
   strip duplicate `#include` lines (customasm rejects a second bank
   definition), check for duplicate symbols, then `artvm asm`.

### Fixed 13-12-2026: a call whose result is discarded

`selcall` in `artisa/abi.c` emitted the `copy ret, r0` only when the call's
result was used. `spill.c` finds the live window for a call's argument
registers in the register copies *after* the call, so without a copy r10–r15
are never marked live and the assert at `spill.c:439` ("dead reg") fires. The
copy is now emitted unconditionally into `i1->to` (`R` when the result is
discarded, which the emitter turns into nothing), as every other target does.
Committed as `3effcdf`, "artisa: emit the call's return copy unconditionally".
It was the last thing between cproc and a compiled program that prints.

### Fixed 13-12-2026: comparison results used as values

Found by writing an ordinary C program (`cproc-tests/demo.c`): a `switch` on a
computed value took the wrong arm. Two bugs in the `reqz`/`rnez` lowering, both
invisible to every earlier test, which only ever *branches* on a comparison —
and there `1`, `-1` and `-2` are equally true.

1. The operand register was `to` whenever the source was not already there, so
   the sequence began `zero to; sub to, to` — always 0, i.e. every `x == 0`
   came out true. Correct: `a0` when the registers differ, `SRN` (copied) when
   they do not.
2. `shrsi #63` leaves 0 or `-1`, and `reqz` then applies `xori #1`, giving
   `-2`. Since a caller may store, add or return the value, it is masked to
   0/1 — `cnew` of equal operands used to yield `-2`.

`qbe-tests/t_boolssa.ssa` is the regression: eleven comparisons summed with
distinct weights, operands routed through a call so nothing folds.

### Done 13-12-2026: data emission, and absolute ROM addresses

A `data` block used to be a hard failure: `main.c` called the shared
`emitdat()`, which writes GAS `.byte`/`.ascii`/`.quad`, and customasm rejects
every one of them. So a string literal made the output unassemblable.

`Target` now has an optional `emitdat`; `main.c` calls it when set, and
`artisa_emitdat` (`artisa/emit.c`) writes the customasm form:

| GAS | ArtISA |
| --- | --- |
| `.byte 1, 2` | `#d8 1, 2` |
| `.ascii "hi"` | `#d "hi"` |
| `.quad x+n` | `#d64 $le((x+n)`64)` |
| `.balign 8` | `#align 64` (**bits**, not bytes) |

Two things in there are not obvious. `$le` is needed because `#d32`/`#d64` are
big-endian and the VM is little-endian, and the `` `N `` suffix is needed or
customasm answers `expected integer with definite size`. And **symbol names
must be mangled**: a leading dot is customasm's *nested* label syntax, which
needs a parent symbol and permits exactly one dot, so `.Lstring.1` is two
syntax errors. `symname()` maps `.` to `_` and nothing else, so the
hand-written runtime's `print_int`, `putchar` and `__start` are unaffected.
The mapping is not injective (`_Lstring_1` would collide), but a collision is
a duplicate label, which customasm rejects — loud, not silent. Namespacing the
per-translation-unit `.L` labels is still the real fix.

**Addresses are now absolute, three words.** `emitaddr()` emits
`ldi #(sym >> 8)`, `shli #8`, `addi #(sym & 0xff)`. A label is a ROM offset
and the image loads at ROM offset 0, so no base register and no PC-relative
window is involved, and `(64 MiB >> 8) = 262,143` is exactly the positive limit
of the 19-bit immediate — the form covers the whole ROM by construction.

`lpc` was one word, and this is the reason it is gone: its field is masked, not
checked (`asm/artisa.ruleset.asm` line 594), so a delta of 256–320 KiB
assembles and decodes as a *negative* — measured, `R1 = 0xFFFF_FFFF_FFFC_B008`
for a 300 KiB delta, a wrong address with no diagnostic. Only above 512 KiB is
it an assembly error. The emitter does not know the layout at the time it emits
a reference (data can come before or after the code), and `#if` cannot branch
on a forward label (`unresolved condition`), so there is no per-reference
choice to make inside the assembler. Three words always, correct everywhere.
Two consequences: reference-heavy code is ~2 words per address bigger than it
used to be, and the old ceiling of a 256 KiB image (`ldi #label`) is gone.

`qbe-tests/t_far.ssa` is the regression: a datum 300 KiB from the code, which
neither `lpc` nor `ldi #label` could reach.

One more alignment fix that data emission exposed: a function now starts with
`#align 32`. A `data` block before the first function leaves the text position
at an arbitrary byte, and `jlw` to a misaligned label truncates the word offset
(`(11-0)/4 = 2`) and lands mid-word — an `IllegalInstruction` at run time.

### Done 13-12-2026: writable data in RAM

The hybrid data model is now complete: read-only data stays in ROM, writable
data goes to the `r29` area, and a program like

```c
int g = 7;  int t;  static int s = 100;
int *p = &g;
```

compiles and runs (`cproc-tests/globals.c`, `ptrs.c`).

**The hard part was not codegen, it was information.** A datum's mutability is
not in the IL, and — the bit that killed the obvious design — a reference is
emitted *before* the datum's section is known. cproc writes
`function $f { load $g }` and then `data $g = …`, so `emitaddr` had no way to
tell whether `g` is a ROM label or a RAM offset. `#if` cannot decide it either
(no forward labels), and inferring it from stores in the code is unsound
(`&g` taken, written through a pointer).

So the section name itself was made the channel, in two steps:

| Where | What |
| --- | --- |
| cproc `mkglobal` | a writable object gets `VALUE_RAM`, which `emitname` renders as a `.ram` suffix: `$g.ram` |
| cproc `emitdata` | `section ".data"` or `section ".rodata"` on each datum, from `d->qual & QUALCONST` |
| cproc `stringdecl` | a string literal is marked const, so it lands in ROM instead of RAM |
| qbe `isram()` | `emitaddr` checks the suffix and emits `mov rd, r29` + `addi rd, #(g - __data_start)` |
| qbe `artisa_emitdat` | `.data` datums are buffered and flushed as one blob in `emitfin`, between `__data_start:` and `__data_end:` |
| `runtime/crt0.asm` | copies `__data_start`..`__data_end` to `r29`, a word at a time |

Four things fall out of that shape, all deliberate:

- **The blob must be contiguous.** A datum's r29 offset is its distance from
  `__data_start`, so a `.rodata` block interleaved in IL order would sit inside
  that distance and shift every writable datum after it. Hence the buffering,
  and hence `__data_start`/`__data_end` exist in every program, adjacent when
  there is nothing to copy.
- **No relocations.** crt0 puts `r29` at a fixed address, so `&g` is the
  constant `0x0100_0000_0001_0000 + (g - __data_start)`, which is why
  `int *p = &g;` is a plain `#d64` and needs no start-up fix-up list.
- **`.bss` costs nothing.** RAM boots zeroed (`artvm/src/memory.rs`), so only
  initialised data is copied.
- **The offset is a 19-bit immediate**, so `emitfin` emits
  `#assert (__data_end - __data_start) < 262144`. A 280 KB global array fails
  the build with that line and nothing else — verified.

The `.ram` suffix is the weak point, and it is a deliberate trade: symbol names
in the `.ql` carry it, and a C identifier that equals a mangled `.ram` name
would collide. That collision is a duplicate label, which customasm rejects,
so it stays loud. Carrying the section on the symbol instead of the name needs
a change to QBE's IL, which is not worth it yet.

### Still missing on the QBE side
- **The duplicate `#include`.** Every emitted file opens with one, and a
  concatenation of two emitted files cannot assemble. `alink.sh` drops all but
  the first.
- **Multiple translation units.** QBE numbers its local labels per input file
  (`.L1`, `.L2`, …; cproc's output shows `.Lbb2`, `.Lbb3`, …), so a second `.ql`
  collides on its first branch. `alink.sh` reports the duplicates instead of
  letting customasm redefine silently; namespacing them is the real fix.
- **`Osalloc`** (non-constant `alloc`, i.e. `alloca`/VLA) dies at emission.
  `fn->dynalloc` would need r31 restored from a frame pointer, which the
  current layout cannot do.
- **`Oswap` with slot operands**, aggregate copies (`Ocopy` with an `RMem`
  source), and scaled memory operands (`RMem.index`) all die rather than
  mis-emit.

## 5. Things about QBE v1.3 worth knowing

Read off the pinned tree, not from memory:

- **Pipeline order** (`main.c:95-117`): `abi1` → `simpl` → `isel` → `rega` →
  `emitfn`. `emitfin` is called **unconditionally** (`main.c:209`).
- **Two-address protocol** is in the emitter, not in isel: the `+`/`-` prefix,
  the `mov`, and amd64's assert `(!req(arg1,to) || req(arg0,to))`.
- **The destination may alias a dying operand.** QBE's allocator is free to
  give a result the register of an operand that dies at that instruction, so
  `to == arg1` really happens. For a commutative op the operands swap for free;
  otherwise the second operand has to be staged (here in `r28`) before the
  `mov` into the destination — `t_alias` is the test that catches it.
- **`Target` has no `rclob` field** (`all.h:47-54`). Callee-saves are whoever
  is outside `rsave`; `artisa_csave[]` lives in `targ.c` and `emit.c` saves
  whichever ones `fn->reg` says are used.
- **`fn->slot` counts 4-byte units**, and *all* slots are non-negative:
  `spill.c:520` adds its slots on top of `fn->slot`, so the `s < 0` case in
  rv64's `slot()` is dead code.
- **`ifconvert` only runs when `T.cansel`** (`main.c`), so the `Osel0/Osel1`
  ops never reach a target with `cansel = 0`.
- **Registers print as their raw enum value** in `printfn` (`parse.c:1297`),
  so dumps show `R1` for `R0`. The emitter must convert to the ArtISA number
  itself: `val - T.gpr0`.
- Helpers available in any target: `newtmp`, `emit`, `emiti`, `getcon`,
  `salloc`, `SLOT`, `rsval`, `req`, `isreg`, `argcls`, `iscmp`, `isload`,
  `isstore`, `optab`.

## 6. ISA facts the emitter needs

From `../artvm/MANUAL.md` and `asm/artisa.ruleset.asm`:

| Need | ArtISA |
| ---- | ------ |
| Two-address ALU | `add rd, rs` is `rd += rs`; `mov rd, rs` first when they differ |
| Compare | `cmp` (u64) / `cmps` (i64) write −1/0/+1 into a *third* register |
| Constant | `ldi rd, #imm19`; wider is `ldi`+`shli`+`ori`, chunked by 18 bits |
| Label address | `ldi #(label>>8)`, `shli #8`, `addi #(label&0xff)` — absolute, 3 words, all 64 MiB; see §4 for why not `lpc` |
| Masks | `andi`/`ori`/`xori rd, #imm19`, sign-extended |
| 32-bit extend | `sxtw rd` / `uxtw rd` — 2-word macros, same register only |
| Load/store | `rmd`/`wmd` (8), `rmws`/`wmw` (4), `rmhs`/`wmh` (2), `rmbs`/`wmb` (1), `[base, #off12]` |
| Push/pop | `wlr [r31, #-8]!` / `rlr [r31], #8` |
| Call/return | `jlw #sym` / `jlr rs` + `rtl` |
| Divide | `divs rd, rs1, rs2`: dividend in `rd`, quotient → `rd`, remainder → `rs2`; `rs1` is read and never written, so `rs1 == rs2` is legal and `divs rd, d, rd` leaves the *remainder* |
| Shift hazard | counts above 63 trap — mask with `andi`, 31 for `w`, 63 for `l` |
| Immediates | the 19-bit field is *signed*: a chunk with bit 18 set sign-extends, so keep chunk values ≤ 0x3FFFF |
| Comments | `;` only. `/* */` is not accepted, and the `#include` may appear once |

Every emitted file must open with `#include "artisa.ruleset.asm"`.

## 7. After QBE works: the cproc side

Not started. Known shape (`BACKENDS.md` §4):

- `cproc/targ.c`: one `alltargs[]` entry — `struct target` is `name`,
  `typevalist`, `typewchar`, `signedchar` (`cc.h:355`).
- `cproc/driver.c:392`: one `hasprefix(target, "artisa-")` branch setting
  `arch` and `qbearch` to `"artisa"`.
- `cproc/configure`: **has no `artisa` case and fails on unknown targets**
  (`configure:271`, "please create config.h manually"). Hand-write `config.h`;
  note that it is gitignored, so the build config must come from somewhere
  reproducible — either a configure case or a committed template plus a copy
  step. Undecided; see §9.2.
- `config.h`'s `assemblecmd`/`linkcmd` are irrelevant for ArtISA: there is no
  object format and no linker.

## 8. Still to be built, beyond the compiler

- **crt0** (assembly, must be first): set `r29` data base and `r30` stdout,
  zero `.bss`, call `main`, `hlt`. Memory map is `FEASIBILITY.md` §5.1.
- **libc-min**: `putchar`, `puts`, `memcpy`, `memset`, `strlen`.
- **"linker"**: concatenate emitted `.asm` + runtime, drop duplicate
  `#include`s, duplicate-symbol check, then `artvm asm`.
- **Test harness**: `qbe-tests/` covers the QBE side already; it still needs a
  C-level differential harness (compile the same `.c` for the host and for
  ArtVM, compare stdout) once cproc works.

## 9. Open decisions

1. **Leaf prologue.** The emitter pushes LR in every function (two
   instructions per leaf). Always-push first, then measure — unchanged, and now
   measurable.
2. **cproc `config.h`** — **decided: a `configure` case**, and done (`cproc` at
   `4f60af1`). The Makefile reconfigures only when `config.h` is missing, for
   another target, or pointing at another qbe.
3. **Data: ROM or RAM.** **Decided: the hybrid.** String literals, `const`
   tables and anything else read-only stay in ROM as labels; mutable data goes
   to the `r29` data area.

   **Both halves are done** (§4). ROM addresses are absolute in three words,
   so all 64 MiB is reachable and the image is no longer capped at 256 KiB;
   writable data is buffered into one blob and reached as
   `r29 + (datum - __data_start)`, which crt0 sets up with a word copy.

   The one thing this needed that is worth remembering: **the backend cannot
   tell whether a datum is mutable at the point it emits a reference**, because
   the IL puts `function $f { load $g }` before `data $g`. So cproc marks it and
   the marker travels in the symbol name (`.ram`), with the section for
   placement. Details in §4.
4. **Code size.** `w` arithmetic costs 3 words (mov + op + `sxtw`) and a
   division of `w` 5–9. An address now costs 3 words instead of 1 `lpc`, which
   is the price of reaching all of ROM; the number to watch, and the first
   thing to attack (e.g. a `#d64` pointer pool read with `lpc`+`rmd`, 2 words,
   if images ever care). Not urgent: the 256 KiB image ceiling is gone.

## 10. Reproduce the current state

```sh
cd qbe && make && ./qbe -h | tail -2          # artisa listed
printf 'export function w $f() {\n@start\n\tret 42\n}\n' > /tmp/f.ssa
./qbe -t artisa /tmp/f.ssa                    # assembly text
cd ../qbe-tests && ./dt.py                    # 28/28 against the host
./build.sh r1                                 # and on the VM: R0 = 0x2a
```

Sample output for rung 1 (`qbe -t artisa` on `ret 42`):

```asm
#include "artisa.ruleset.asm"

f:
	wlr [r31, #-8]!
	ldi r0, #42
	rlr [r31], #8
	rtl
; end function f
```
