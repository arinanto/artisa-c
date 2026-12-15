# QBE `artisa` backend — what this fork adds

`qbe/` is not a modified QBE so much as QBE plus one more target. Everything
ArtISA-specific lives in `qbe/artisa/`; the shared files change by a few dozen
lines to accommodate a fifth backend and are otherwise untouched. If you know
the other backends (`amd64/`, `arm64/`, `rv64/`), this one is the same shape.

| | |
| --- | --- |
| Upstream | `git://c9x.me/qbe.git`, MIT, released as tags (`v1.3` = `c081897`) |
| Branch | `artisa`, forked from `v1.3` |
| Tip | `97a40cf` |
| Diff vs `v1.3` | 2051 added lines, 4 removed, 8 files — of which 2010 lines are `artisa/*` |
| Submodule of | `artisa-c/`, branch `artisa` |

`FUTURE.md` is the state of the work and what is next; this file is the
reference for **what was changed and why**, which is what a rebase or a bug hunt
needs. `ISA_PROPOSAL.md` covers the ISA changes the backend depends on.

## 1. Files

### 1.1 New, in `artisa/`

| File | What |
| ---- | ---- |
| `all.h` | register enum (`R0`…`R31` and `F0`…`F30`), `NGPR` = 32, `NFPR` = 31, caller/callee counts, `RSCR` = r28, `R29`/`R30`/`R31` fixed-purpose, `MAKESURE`s tying both banks to `Tmp0` |
| `targ.c` | `T_artisa`, `artisa_rsave[]` (r0–r15 and f0–f15 caller-save), `artisa_csave[]` (r16–r27 and f16–f30 callee-save), `RGLOB` = r28\|r29\|r30\|r31 |
| `abi.c` | argument and return lowering: `retregs`, `argregs`, `memargs`, `selpar`, `selret`, `selcall`; GP in r10–r15/r0, doubles in f10–f15/f0 |
| `isel.c` | `fixarg` (constants into registers, slots, `w`→`l` widening, float constants), `selcmp` (integer), float comparisons left for `emit.c`, `Oneg` lowering for doubles, frame slots for constant `alloc` |
| `emit.c` | the whole assembly text: prologue/epilogue, frames, two-address conversion for both banks, constant materialisation, memory operands, address materialisation, float ops/comparisons/conversions, data emission, `emitfin` |

### 1.2 Shared files touched, and why

| File | Change | Reason |
| ---- | ------ | ------ |
| `Makefile` | `ARTISAOBJ`, appended to `OBJ`; `$(ARTISAOBJ): artisa/all.h` | a new target is a new set of objects |
| `all.h` | `Target.emitdat` — optional, NULL means the shared GAS emitter | data directives are target-specific (see §3.5) |
| `all.h` | `Target.ascmt[2][4]` — comment delimiters | customasm has no `/* */`; artisa uses `;` |
| `main.c` | `T_artisa` in `tlist[]` | `-t artisa` |
| `main.c` | `emitcom()` honours `ascmt` | comments in the emitted file |
| `main.c` | `data()` calls `T.emitdat` when set | see above |

Both `all.h` fields are additive and default to the old behaviour, so the other
four targets emit byte-identical output. That is checked indirectly by the
`qbe-tests` differential suite (which compares against the host `amd64_sysv`
backend) rather than by golden files — see §4.

## 2. The register model

The file is laid out for QBE, which allocates one contiguous range from `gpr0`
and treats fixed-purpose registers as live for the whole function (`rglob`).

| Registers | Role |
| --------- | ---- |
| r0 | return value |
| r1–r9 | scratch, caller-saved |
| r10–r15 | arguments 1–6 |
| r16–r27 | callee-saved (12) |
| r28 | **emitter scratch** — in `rglob`, never allocated |
| r29 | data base, written once by crt0 |
| r30 | stdout port, ditto |
| r31 | stack pointer, seeded by the VM |

`NGPR` = 32 so the allocatable range is `r0`…`r31` with `rsave` alone deciding
caller- from callee-save; QBE's `ralloctry` refuses to hand out a register that
is in `rglob`, which is how r28–r31 stay out of the allocator without a special
case.

The float bank mirrors it, with one unavoidable exception:

| Registers | Role |
| --------- | ---- |
| f0 | double return value |
| f1–f9 | scratch, caller-saved |
| f10–f15 | double arguments 1–6, independent of r10–r15 |
| f16–f30 | callee-saved (15) |
| f31 | **emitter float scratch** — outside the enum, never allocated |

`NFPR` = 31, giving `fpr0 = F0` (enum value 33) through `F30` (value 63). The
limit is QBE's register window, not the machine: register references start at
1 and `Tmp0` = 64 is the first temporary, so only 63 register values fit under
it. 32 integer + 31 float exhausts that; f31 keeps its hardware number as the
float scratch instead of entering the allocator. `nrsave` is `{16, 16}` (GP,
FP caller-save), and `artisa_csave[]` lists both banks' callee-saved registers
for the prologue/epilogue. There are still at most six arguments total, so the
old argument-limit boundary does not move.

## 3. ArtISA-specific emission decisions

Each of these is a place where the ISA forced a choice; the reasoning is worth
keeping because two of them were measured, not assumed.

### 3.1 Two-address arithmetic

`add rd, rs` is `rd += rs`, so a three-address QBE instruction needs a `mov`
first whenever the destination is not already the first source. That
conversion is in `emit.c` only — `isel` stays target-neutral.

### 3.2 `w` arithmetic needs `sxtw`

`int` is 32-bit in a 64-bit register with the upper half unspecified. After any
`add`/`sub`/`mul`/`shl` on `w`, the emitter re-establishes the sign with `sxtw`
(two words as a macro). This is why `w` arithmetic costs ~3 words, and it is the
first thing to attack if images ever need to shrink.

### 3.3 Constants: 18-bit chunks, not 19

`ldi`'s immediate is signed 19-bit and sign-extends. A chunk with bit 18 set
would therefore bleed ones into the bits above it, so `ldbits()` walks a wide
constant in **18**-bit chunks: `ldi`, then `shli #18` / `ori #chunk` per chunk.
32-bit constants take 3 words, 64-bit take 7.

### 3.4 Addresses: absolute, three words

`emitaddr()` materialises a label as `ldi #(sym >> 8)`, `shli #8`,
`addi #(sym & 0xff)`. A label is a ROM offset (region tag 0) and the image loads
at offset 0, so the address needs no base register and no PC-relative window,
and `(64 MiB >> 8) = 262,143` is exactly the positive limit of the immediate —
the whole ROM is reachable by construction.

`lpc rd, #(sym - $)` would be **one** word, and it was what this backend used
first. It is gone because its immediate is *masked*, not range-checked
(`asm/artisa.ruleset.asm`: `(imm & 0x7FFFF)`): a delta between 256 KiB and
512 KiB assembles and decodes as a negative. Measured at a 300 KiB delta, the
label came out as `0xFFFF_FFFF_FFFC_B008` — a wrong address with no diagnostic.
Only past 512 KiB is it an assembly error. Since the emitter cannot know the
final layout when it writes a reference, it cannot choose per reference, and
customasm's `#if` cannot decide it either (`unresolved condition` on a forward
label). Three words always beats one word usually.

Two side effects worth knowing: the old 256 KiB limit on the *image* (imposed by
`ldi #label`) is gone, and functions begin with `#align 32`, because a data
block ahead of the code leaves the text position at an arbitrary byte and `jlw`
to a misaligned label truncates the word offset (`(11-0)/4 = 2`) and lands
mid-word.

### 3.5 Data emission is ours (`Target.emitdat`)

The shared `emitdat()` writes GAS — `.byte`, `.ascii`, `.quad`, `.balign`. ArtISA
assembles with customasm, so the artisa backend supplies its own:

| GAS | ArtISA | Note |
| --- | --- | --- |
| `.byte 1, 2` | `#d8 1, 2` | |
| `.ascii "hi"` | `#d "hi"` | no terminator |
| `.quad x+n` | `#d64 $le((x+n)`64)` | `$le` because `#d*` is big-endian; the `` `N `` suffix is required or customasm says "expected integer with definite size" |
| `.balign 8` | `#align 64` | **bits**, not bytes |

Two traps live here. **Symbol names must be mangled**: a leading dot is
customasm's *nested* label syntax, which needs a parent symbol and allows exactly
one dot, so `.Lstring.1` is two syntax errors. `symname()` maps `.` to `_` and
nothing else, which leaves the hand-written runtime (`print_int`, `putchar`,
`__start`) untouched. The mapping is not injective; a collision is a duplicate
label, which customasm rejects, so it fails loudly rather than aliasing.

### 3.5a Booleans must be 0 or 1, and the operand must be a different register

Two traps live in the `reqz`/`rnez` lowering, both found by running a real C
program (`cproc-tests/demo.c`) rather than by the test suite:

- **The source register cannot be the destination.** The idiom is
  `zero t; sub t, x; or t, x; shrsi t, #63`, so `x` has to live outside `t`:
  `a0` when the registers differ, `SRN` (copied) when they do not. Using `to`
  in the differing case makes the sequence compute `to - to` — always 0, so
  every comparison reads as "equal".
- **The result must be masked.** `shrsi` leaves 0 or `-1`, and `reqz` then
  applies `xori #1`, which turns `-1` into `-2`. A branch does not care, but a
  caller that stores, adds or returns the value does — so the sequence ends in
  `andi #1`.

`qbe-tests/t_boolssa.ssa` covers both: eleven comparison results combined into a
weighted sum.

### 3.6 Writable data: the `.ram` suffix, and the buffered blob

Read-only data stays in ROM. Writable data has to live in RAM, reached as
`r29 + offset`, and that needs a *different instruction sequence* — so the
emitter has to know which kind each symbol is. **It cannot.** The IL puts the
reference before the datum:

```
function w $f() { %.1 =w loadw extern $g ... }
export data $g = align 4 { w 7, }
```

`#if` cannot branch on a forward label, and inferring "is it stored?" from the
code is unsound (a pointer to `g` written through looks like a plain load).

So the placement travels in the **symbol name**: cproc appends `.ram` for a
non-const object (`emitname`, `VALUE_RAM`), and `emitaddr` checks for the
suffix. `isram()` is the whole of the backend's side. The cost is the suffix in
the `.ql` text and a theoretical collision (loud, see §3.5); the alternative is
a mutability field in QBE's IL, which is a much bigger change to upstream.

Placement itself follows the section cproc asks for (`section ".data"` vs
`".rodata"`, carried in `Lnk.sec`):

- `.rodata`, and **no section at all** (what hand-written IL and `qbe-tests/`
  get), is emitted in place, in ROM.
- `.data` is buffered to a `tmpfile()` and flushed by `artisa_emitfin` as one
  contiguous blob between `__data_start:` and `__data_end:`.

Contiguity is the requirement that forces the buffering: a datum's r29 offset is
its distance from the blob's start, so a `.rodata` block interleaved in IL order
would sit inside that distance and shift every writable datum after it. The
blob is 8-byte padded so `runtime/crt0.asm` can copy it a word at a time, and
`emitfin` emits `#assert (__data_end - __data_start) < 262144` — the reach of
the 19-bit immediate the offset is added with. A 280 KB global array fails the
build on that line and nothing else.

No relocation machinery is needed anywhere: crt0 puts `r29` at a fixed address,
so `&g` is the constant `0x0100_0000_0001_0000 + (g - __data_start)`, and a
static initialiser like `int *p = &g;` is a plain `#d64`.

### 3.7 Rejected: `#bankdef` / `#bank`

customasm's bank feature is the idiomatic way to describe more than one address
space, and artvm's embedded ruleset already uses it — `asm/artisa.ruleset.asm`
defines a single bank:

```
#bankdef rom {
    #bits 8
    #outp 0
}
```

with **no `#addr`**, which is exactly why §3.4 may assume a ROM label's value is
its image offset, and why `alink.sh` must strip duplicate `#include` lines (a
second `#bankdef rom` is a redefinition).

A second bank does work as an address space. Declaring
`#bankdef ram { #addr 0x0100000000010000  #size 0x10000 }` and placing a label
in it gives that label its full RAM address, verified by materialising it and
reading `R1 = 0x0100_0000_0001_0000`. That would have made the `.ram` suffix
unnecessary — the assembler, not the emitter, would know where a datum lives.

It was rejected for three reasons:

1. **Banks fix values, not instructions.** The emitter still has to choose
   between "base + offset" (2 words) and "absolute" (3 words). With both
   sections expressed as bank addresses, the only correct uniform form is a
   full 57-bit materialisation: four 18-bit chunks, **7 words**, for every data
   address in the program. That is the opposite direction from §3.4's
   three-word compromise, and addresses are already the measured cost centre.
2. **A RAM bank has no loader.** The VM copies the image to ROM offset 0 and
   nothing else (`artvm` MANUAL §7), so bytes destined for RAM never arrive
   there. The init image plus the crt0 copy is required under *any* scheme; a
   RAM bank would only add address bookkeeping beside it.
3. **Two sources of truth.** Each writable datum would have to appear twice —
   once in the RAM bank for the address, once in ROM for the bytes — with
   nothing to detect the two drifting apart.

Banks earn their keep the day `artvm` grows a loader for a segmented image: then
`#bank`/`#outp` is the right encoding and the copy loop disappears. That is an
`artvm` change, not a compiler one. A cheaper, immediate win on that side is
`#size 0x4000000` (and an explicit `#addr 0`) on the `rom` bank, which would
make "image overflows ROM" an assembly error.

### 3.8 Floating point: f64 only, no `Ks`, `fcmp` is not enough

ArtISA's machine has 32 f64 registers and no f32, no float immediate, no
negate, and compares `f64` with three 0/1-producing instructions. The backend
therefore supports **only** QBE class `Kd`: `Ks`/`%s` dies by name in `isel`
and `emit` rather than rounding silently. cproc's half of that decision is the
`floatisdouble` target flag described in `CPROC_README.md`: C `float` is the
same type as `double`, so no QBE `s` is ever produced from C.

- **Arithmetic** is two-address in `fd` like the integer ALU: `fadd`/`fsub`/
  `fmul`/`fdiv` with `fmov` staging, including a dying second operand held in
  `f31` via `stage2f`.
- **Comparisons** use `feq`/`flt`/`fle`, not `fcmp`: `fcmp` orders NaNs by
  total_cmp, whereas C needs NaN-false IEEE predicates. `cned` is `feq` +
  `xori #1`; `cgtd`/`cged` swap the operands of `flt`/`fle`; `cod`/`cuod`
  AND/invert two self-`feq`s. The comparison op is kept through isel and
  emitted directly in `emitins`, since it has no target opcode.
- **Unary negation** is an exact sign-bit flip, lowered in isel to
  `Ocast Kl` (fmbfr), `Oxor` with `INT64_MIN`, `Ocast Kd` (fmbrf); the
  allocator supplies both GP temporaries. This preserves -0.0 and NaN bits.
- **Conversions** map `fcld`/`fclsd` in, `fcdl`/`fcdls` out, `fmbrf`/`fmbfr`
  for bit moves (`Ocast`). `uwtof` zero-extends its `w` operand with `uxtw`
  before `fcld`; `dtosi`/`dtoui` with `w` result end in `sxtw` to restore the
  backend's sign-extended `Kw` convention.
- **Constants** have no float immediate: `ldcon` builds the 64-bit pattern in
  the GP scratch with the usual 18-bit chunk ladder and moves it in with
  `fmbrf`. Float data (`d` in QBE data blocks) is emitted as `#d64` bits like
  ordinary integers, so ROM/RAM placement works unchanged.
- **Loads and stores** use `rmf`/`wmf`; frame and spill slots are the same
  8-byte slots as integers. Callee-saved f16–f30 are saved/restored with
  `wmf`/`rmf` in the prologue/epilogue.
- **ABI** puts doubles in `f10`–`f15`, returns them in `f0`, and keeps the
  existing six-argument cap; `RCall` packs the GP and FP counts in separate
  nibbles so `retregs`/`argregs` can mark both files live.

### 3.9 Not implemented, by construction

Each of these `die()`s with a message rather than mis-emitting: `Osalloc`
(non-constant `alloc`), single-precision floating point (`Ks` in hand-written
IL), structs by value in arguments or returns, more than six arguments,
`Oswap` with slot operands, aggregate copies (`Ocopy` with an `RMem` source),
scaled memory operands (`RMem.index`), `common` or thread-local data, and
sections other than `.data`/`.rodata`.

## 4. Verifying a change

```sh
cd qbe && make          # no warnings, and that is enforced by habit, not CI
cd ../qbe-tests && ./dt.py
```

`qbe-tests/` is a differential ladder: each `*.ssa` is compiled for ArtISA and
for the host `amd64_sysv`, and the two results are compared, so the expected
values are never hand-written. 30 tests, covering arithmetic, division,
comparison, comparison results *used as values*, `f64` arithmetic/comparisons/
conversions/calls, spills, recursion, symbol addresses, data emission and a
datum 300 KiB into the image.

## 5. Maintaining the fork

The base is tag `v1.3` (`c081897`). QBE *does* tag releases, sparsely; when one
lands, rebase `artisa` onto it rather than merging, and keep the commits
separate so a bad one can be dropped. The float work described in §3.8 is
commit `97a40cf` on top of `7beb7b9` (all in `artisa/`).

| Commit | Adds |
| ------ | ---- |
| `a007645` | target skeleton (`all.h`, `targ.c`, `Makefile`, `main.c`) |
| `23dafa2` | ABI, selection, emission |
| `3effcdf` | the return copy a call emits even when its result is discarded (a `spill.c:439 "dead reg"` assert otherwise) |
| `bbf888f` | data emission, absolute addresses, symbol mangling, alignment |
| `89c4e64` | RAM placement, the `.ram` channel, the buffered blob |
| `97a40cf` | floating point: f-bank, f64-only ABI, `Kd` arithmetic/comparisons/conversions |

Conflict risk is concentrated in the three shared files — `all.h` (`Target` is
edited by every upstream release that touches a backend interface), `main.c`
(`tlist[]`, `emitcom`), `Makefile` (the object lists). `artisa/*` cannot
conflict: it is new files in a directory upstream does not have.

When upstream changes `struct Target`, the two fields this fork adds are
`emitdat` and `ascmt`; if a rebase drops either, the compiler fails to build
rather than mis-emitting, because both are referenced unconditionally from
`main.c` when the artisa target is selected.

## 6. Licence

Upstream QBE is MIT; the backend and the shared-file edits carry the same
licence as the rest of `qbe/`. The GPLv3 `LICENSE` at `artisa-c/` covers this
repository's own files (runtime, link step, tests, documents), not the
submodule.
