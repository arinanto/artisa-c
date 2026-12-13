# QBE `artisa` backend — handoff

Where the QBE backend stands, and what to do next in order. Written
12-12-2026, after the target skeleton was committed; revised the same evening,
after ABI lowering, selection and emission landed and the verification ladder
passes to rung 5.

Companion documents: `ISA_PROPOSAL.md` (the ISA changes, landed), `BACKENDS.md`
(why QBE + cproc), `FEASIBILITY.md` (the runtime, memory map and ABI).
Tests live in `qbe-tests/` (see its README).

---

## 1. State

| Item | Value |
| ---- | ----- |
| `qbe/` branch | `artisa`, at `3effcdf`, off tag `v1.3` (`c081897`) |
| `qbe/` working tree | clean, and a submodule of `../artisa-c/` |
| `qbe/` remotes | `origin` = `git@github.com:arinanto/qbe.git`, `upstream` = `git://c9x.me/qbe.git` |
| `cproc/` branch | `artisa` at `42d09ce` ("Add artisa target"), also a submodule of `../artisa-c/` |
| Pushed | `qbe/artisa` at `3effcdf` (ABI, selection, emission, plus the return-copy fix) and `cproc/artisa` at `42d09ce` |
| Builds | clean, no warnings (`make` in `qbe/`) |
| Generates | `qbe -t artisa` emits Assembly text that `artvm asm` accepts |
| Tests | 25/25 in `qbe-tests/` (ladder rungs 1–5 plus 20 targeted cases) |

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
| `emit.c` | **Done.** Prologue/epilogue, frame, constant materialisation, memory operands, the two-address conversion, jumps. `artisa_emitfin` stays a deliberate no-op. |

Changes outside `artisa/`:

| File | Why |
| ---- | --- |
| `all.h` | `Target.ascmt[2][4]`: comment delimiters, because customasm has no `/* */`. |
| `main.c` | `emitcom()` uses them; the default output is byte-identical to before. |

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

### Still missing on the QBE side
- **Data emission.** `main.c`'s `data()` calls the shared `emitdat()`, which
  writes GAS `.byte`/`.ascii`/`.quad`. ArtISA needs `#d`/`#d8`/`#d64` instead,
  so any `.ssa` with a data section produces text customasm rejects. String
  literals need this, and so do mutable globals — which also need a decision
  about ROM versus the `r29` data area (labels are ROM; RAM needs a base+offset).
- **The duplicate `#include`.** Every emitted file opens with one, and a
  concatenation of two emitted files cannot assemble. `alink.sh` keeps exactly
  one, at the top.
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
| Label address | `lpc rd, #(label - $)` — one word, position independent |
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
2. **cproc `config.h`** — `configure` case (reproducible, forks a shell script)
   vs a committed `config.artisa.h` template plus a copy step. Undecided;
   needed before the cproc patch is committed.
3. **Data: ROM or RAM.** Labels are ROM offsets, so `lpc`/`ldi` addresses a
   literal or a `const` table; a mutable global needs the `r29` base plus an
   offset, and something has to place and zero it. Both need a data emitter
   (see §4). This decision shapes the linker and crt0.
4. **Code size.** `w` arithmetic costs 3 words (mov + op + `sxtw`) and a
   division of `w` 5–9. The image limit is 256 KiB and every address reference
   is one `lpc`, so this is not urgent — but it is the number to watch, and the
   first thing to attack (e.g. skipping `sxtw` when the value is only compared
   or narrowed) if images get tight.

## 10. Reproduce the current state

```sh
cd qbe && make && ./qbe -h | tail -2          # artisa listed
printf 'export function w $f() {\n@start\n\tret 42\n}\n' > /tmp/f.ssa
./qbe -t artisa /tmp/f.ssa                    # assembly text
cd ../qbe-tests && ./dt.py                    # 25/25 against the host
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
