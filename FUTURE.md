# FUTURE — where the toolchain stands, and what comes next

Living document: it is meant to be edited as work continues, and the log at the
end is appended to rather than rewritten. It replaces the two handoff files
(`QBE_HANDOFF.md`, `CPROC_HANDOFF.md`), whose *reference* material now lives in
`QBE_README.md` and `CPROC_README.md`, and whose *state* is below.

**Snapshot: 15-12-2026.** `qbe` `97a40cf`, `cproc` `80a1deb`,
`artisa-c` `c1f4630`, working tree clean.

## 1. What this is

A C toolchain for ArtISA, the VM in `../artvm/`. `cproc` parses and lowers C to
QBE's IL; `qbe` with an `artisa` backend turns that into ArtISA assembly text;
`alink.sh` prepends `runtime/crt0.asm`, appends `runtime/libc-min.asm`, keeps
one `#include`, and hands the result to `artvm asm`. There is no object format
and no linker; an image is one block of code assembled by the VM.

Both upstreams are submodules on an `artisa` branch: `qbe` forked from tag
`v1.3`, `cproc` from upstream `master` at `d1c53dd`. What was changed in each,
and why, is in `QBE_README.md` and `CPROC_README.md`.

## 2. What works

| Capability | Proven by |
| --- | --- |
| `int`, `char`, `long`, arithmetic, `w`↔`l` conversions | `qbe-tests/t_int`…`t_kons`; `cproc-tests/count.c` |
| Floating point (`f64` only; C `float` aliases `double`) | `qbe-tests/t_float`, `t_floatcall`; `cproc-tests/float.c` |
| All operators, `?:`, `&&`/`\|\|`, `switch`, loops | `cproc-tests/demo.c` |
| Comparisons used as values (`x = (a == b)`) | `qbe-tests/t_boolssa` |
| Functions to 6 args, recursion, indirect calls | `qbe-tests/t_recur`, `t_six`, `t_ptr2` |
| Pointers, arrays, pointer arithmetic, `sizeof` | `cproc-tests/ptrs.c`, `demo.c` |
| String literals and `const` data in ROM | `cproc-tests/hello.c` |
| Mutable globals — initialised, zero-initialised, `static` | `cproc-tests/globals.c` |
| Static initialisers holding addresses (`int *p = &g`) | `cproc-tests/ptrs.c` |
| Addresses anywhere in 64 MiB of ROM; far references | `qbe-tests/t_far` |
| Up to 256 KiB of writable data, copied to `r29` by crt0 | `demo.c`, `globals.c` |
| Runtime: `putchar`, `puts`, `print_int`, `malloc`, `free` | all `cproc-tests/` |

`make check` = **30/30** `qbe-tests` (differential against the host `amd64_sysv`
backend), **196/196** cproc frontend tests, and seven C programs on the VM.
`cproc-tests/demo.c` was additionally diffed against the same file built with
the host `cc`, which is how its output is known to be right rather than merely
present; `float.c` matches the host except `sizeof(float)` (8 here, 4 there),
which is the documented alias.

Decisions already made, not to be re-litigated without a reason:

- `char` is **signed** (ISA has `rmb` and `rmbs`; either works, `int8_t` expects 1).
- cproc's `config.h` comes from **`configure`**, not a committed template.
- The "linker" is **`alink.sh`**, not a cproc stage (there are no object files).
- Data model is **hybrid**: read-only in ROM (absolute 3-word addressing),
  writable in RAM (`r29` + offset, one contiguous blob copied by crt0).
- Floating point is **f64 only**: the machine has no f32, so cproc aliases C
  `float` to `double` and the QBE backend rejects `Ks` by name.
- stdio-style library work is deferred; the runtime is five routines (three
  printing, `malloc`/`free`). The allocator lives in assembly because a C
  runtime file would trip the multiple-TU label collision; it is C-callable
  and per image, which is all a bare-metal VM needs.

## 3. What does not work, and how it fails

The failure mode matters more than the gap: everything below fails loudly,
at a specific stage.

| Gap | Fails how |
| --- | --- |
| Single precision (`Ks` / `%s`) in hand-written QBE IL | `die("artisa: single-precision floating point is not supported")`; C `float` is `double` |
| 64×64→128-bit multiplication (`__int128` / multiply-high) | `cproc` rejects `__int128` at parse time; QBE IL has no high-half multiply op, and `qbe/artisa/emit.c`'s `Omul` discards `mul`'s second result (`rs2`/`r28`). The ISA itself has it (`mul rd, rs1, rs2`: low 64 in `rd`, high 64 in `rs2`), but C cannot request it, so 64-bit bignum code falls back to emulation or 32-bit limbs (`examples/rsa.c`) |
| Structs/unions by value in arguments or returns | `die` in `abi.c` (`selpar`/`selret`) |
| Passing more than 6 arguments | `die` in `abi.c` |
| Variadics | `die` on `%…` vararg instructions |
| `alloca`, VLAs | `die` on `fn->dynalloc` |
| Aggregate copies, `Oswap` with slots, scaled memory operands | `die` in `emit.c` |
| `common` / thread-local data | `die` in `artisa_emitdat` |
| More than ~256 KiB of writable data | `#assert (__data_end - __data_start) < 262144` fails at assembly |
| More than one translation unit | duplicate `.L` labels; `alink.sh` reports them and stops |
| Anything in `<stdio.h>`, `<string.h>`, `<stdlib.h>` (except `malloc`/`free` declared in `artisa.h`) | not provided; a reference is an unresolved symbol at assembly |
| Image larger than 64 MiB of ROM | nothing checks it yet (`artvm`'s ruleset has no `#size`) |

## 4. Next, in order

1. **64×64→128-bit multiplication, so `rsa64.c` can use 64-bit limbs.**
   ArtISA's `mul rd, rs1, rs2` already returns the low 64 bits in `rd` and the
   high 64 bits in `rs2`; what is missing is a way to ask for both from C/QBE.
   `cproc` does not parse `__int128`, and QBE IL has no multiply-high op, so
   `emit.c` uses `r28` as the second-result sink and throws the high half away.
   The smallest useful addition is a single-result multiply-high (a QBE op plus
   a cproc builtin, or lowering `unsigned __int128` multiplication) that keeps
   the existing 64-bit ABI; a full `__int128` type would also have to settle a
   two-register argument/return layout. `examples/rsa.c` currently uses 32-bit
   limbs and measured about 2.8× the assembly's instructions per Montgomery
   multiplication; the hand-written `abn.impl` uses 64-bit limbs directly.
   *Next because the ISA support already exists and this is the blocker for
   `examples/rsa64.c`.*
2. **Multiple translation units.** QBE numbers its local labels per input file
   (`.L1`, `.Lbb2` …), so two `.ql` files collide on the first branch. Either
   namespace them in the emitter (a per-TU prefix) or teach `alink.sh` to
   rename; then the concatenation step becomes a real link. *Blocks any program
   that is more than one file, and everything else here is easier to test once
   programs can be several files.*
3. **Grow the runtime.** `malloc`/`free` now exist (minimal first-fit free
   list over RAM past `__data_end`, 16-byte aligned, coalescing). Still missing:
   `strlen`, `memcpy`, `memset`, `strcmp`, `putstr`, and a float printer now that
   the compiler has doubles. *The C subset is already capable of writing
   non-trivial programs, and the library is the limiting factor.*
4. **Structs and unions by value.** `abi.c` argument/return lowering plus
   aggregate copies in `emit.c`. *Most real C uses them, and the work is
   contained in two files.*
5. **Writable data past 256 KiB.** The `r29` offset is added with a 19-bit
   immediate. Either a two-step add (`shli`/`addi` chain) or a documented cap;
   the `#assert` already makes the boundary explicit.
6. **Compile real code and fix what breaks.** The highest-yield activity so
   far: writing one ordinary program (`demo.c`) found two comparison bugs the
   then-28-test differential suite could not, because it never used a
   comparison result as a value. Pick a small upstream C program, compile it,
   diff against the host.
7. **Code density, if it ever matters.** `w` arithmetic is 3 words
   (mov + op + `sxtw`), an address is 3 words, a leaf function still pushes LR.
   All measurable now; none urgent.

## 5. Traps worth remembering

Learned the hard way, mostly from customasm and the ISA; each is recorded where
it applies in `QBE_README.md` §3, but they are worth one list:

- **`i19` immediates are masked, not range-checked** (`asm/artisa.ruleset.asm`).
  A value between 256 KiB and 512 KiB assembles and decodes as a *negative*. Applies to
  `ldi`, `addi`, and `lpc`. The compiler therefore checks its own ranges.
- **`#if` cannot see a forward label** ("unresolved condition"), so no emitted
  expression can choose between two encodings based on a symbol's final value.
- **`$le(x`64)`**: data directives are big-endian, the VM is little-endian, and
  without the `` `N `` suffix customasm says "expected integer with definite size".
- **`#align` counts bits**, so 8 bytes is `#align 64`.
- **A leading dot in a label is *nested-label* syntax**, and only one dot is
  allowed — hence the symbol mangling.
- **The image is ROM-only**: `artvm` copies it to ROM offset 0, so anything
  destined for RAM must be copied by code.
- **RAM boots zeroed**, so `.bss` needs nothing; only initialised data is copied.
- **`r29` is at a fixed address**, which is why every `&global` is a
  compile-time constant and there is no relocation machinery.
- **Booleans must be masked to 0/1** and their operand must not be the
  destination register — the `reqz`/`rnez` bug that `t_boolssa` now guards.
- **QBE has 63 register slots per target** (`Ref.val` 1..63; `Tmp0` = 64), so
  after r0..r31 only f0..f30 fit. f31 is the emitter's float scratch, outside
  the enum and never allocated; an f64-only target is at that ceiling.
- **The `.ram` name suffix is a workaround**, not a design: it exists because
  QBE's IL emits a reference before the datum's section. A maintainer who finds
  it odd should read `QBE_README.md` §3.6 before replacing it.

## 6. How to verify and reproduce

```sh
make                     # qbe, then cproc configured for artisa-unknown-elf
make check               # 30 qbe-tests + 196 cproc tests + 6 C programs
make clean               # both submodules; config.h/config.mk stay

./cproc-tests/build.sh NAME              # compile cproc-tests/NAME.c, link, run
cproc/cproc -S -o /tmp/x.ql foo.c && ./alink.sh -r /tmp/x.ql   # by hand
```

`QBE=`, `CPROC=`, `ALINK=` and `ARTVM=` override the binaries; the VM is looked
for at `../artvm/target/release/artvm`. `make` reconfigures cproc only when
`config.h` is missing, for another target, or naming another qbe.

## 7. Where the details live

| File | What |
| --- | --- |
| `README.md` | orientation: layout, build, use, test, status |
| `QBE_README.md` | the `artisa` backend, decision by decision, including rejected designs |
| `CPROC_README.md` | every cproc patch, and why; what a rebase needs |
| `FEASIBILITY.md` | memory map, calling convention, runtime plan, risks |
| `BACKENDS.md` | why cproc + QBE rather than anything else |
| `ISA_PROPOSAL.md` | the ISA changes this toolchain needed (landed in `artvm` 2.1.0) |
| `qbe-tests/README.md` | the differential test ladder |

## 8. Log

- **13-12-2026** — rung 6 and far past it. Call-with-discarded-result fix
  (`qbe 3effcdf`); data emission for customasm, absolute ROM addressing, symbol
  mangling, word alignment (`qbe bbf888f`); writable data in RAM with the
  `.ram` channel and the buffered blob (`qbe 89c4e64`, `cproc 4f60af1`);
  two comparison bugs found by writing `demo.c` (`qbe c57c64c`). Added
  `QBE_README.md`, `CPROC_README.md`, `FUTURE.md`; the handoff files and the
  process notes they carried are folded into those.
- **15-12-2026** — floating point, after `artvm` gained its f-bank. QBE's
  `artisa` target now exposes f0–f30 (f31 stays the emitter scratch because 64
  registers would not fit below `Tmp0` = 64), takes doubles in f10–f15 and
  returns them in f0, and emits fadd/fsub/fmul/fdiv, IEEE `feq`/`flt`/`fle`
  comparisons, int↔double conversions, `fmov`/`fmbrf`/`fmbfr`, `rmf`/`wmf`,
  and callee-saved f16–f30; negation lowers to a GP sign-bit xor. cproc aliases
  C `float` to `double` (`target.floatisdouble`) so it never emits QBE `s`.
  Added `qbe-tests/t_float`, `t_floatcall` (30/30) and `cproc-tests/float.c`
  (6 C programs); updated the docs. Landed as `qbe 97a40cf`, `cproc 80a1deb`,
  `artisa-c c1f4630`, with the docs refreshed to record the committed state.
- **15-12-2026** — minimal `malloc`/`free` in `runtime/libc-min.asm`, declared in
  `runtime/artisa.h`: lazy in-RAM state just past `__data_end`, 16-byte
  aligned blocks, sorted first-fit free list with both-neighbour coalescing,
  heap capped 64 KiB below the stack at first allocation. Added
  `cproc-tests/malloc.c` and its `make check` case (7 C programs). Per-program
  allocation is the intended model (one image per program, bare metal), so the
  allocator stays in the always-linked assembly runtime rather than waiting on
  multiple translation units.
- **15-12-2026** — added `examples/chacha20.c` and `examples/rsa.c`. Writing the
  RSA port exposed the missing 64×64→128-bit multiply: ArtISA's `mul` has the
  high half in `rs2`, but cproc has no `__int128` and QBE IL has no
  multiply-high, so the C keygen uses 32-bit limbs (about 2.8× the assembly's
  instructions per Montgomery multiplication). Recorded the gap in §3 and put
  exposing the high half first in §4, so the next port can use 64-bit limbs in
  `rsa64.c`.
