# cproc `artisa` target — handoff

Where the cproc half of the ArtISA toolchain stands, and what to do next in
order. Written 12 December 2026, after the QBE backend started generating
assembly.

Companion documents, in this directory: `CPROC_README.md` (the patch, edit by
edit, for a rebase), `QBE_HANDOFF.md` (the QBE target: state,
decisions, ISA notes), `FEASIBILITY.md` (memory map, calling convention,
runtime), `BACKENDS.md` (why cproc + QBE), `ISA_PROPOSAL.md`.
Tests for the QBE side: `qbe-tests/`; end-to-end C programs: `cproc-tests/`;
the runtime and the link step: `runtime/`, `alink.sh`.

---

## 1. State

| Item | Value |
| ---- | ----- |
| `cproc/` branch | `artisa` at **`4f60af1`** (target, then sections), off upstream `main` (`d1c53dd`); `42d09ce` is pushed, `4f60af1` is local |
| `cproc/` remotes | `origin` = `git@github.com:arinanto/cproc.git`, `upstream` = `https://git.sr.ht/~mcf/cproc` |
| `cproc/` tree | clean; two patches, 62 lines in all (`configure`, `driver.c`, `targ.c`, `cc.h`, `decl.c`, `qbe.c`) |
| `qbe/` | `artisa` at `c57c64c`: assembly, data, ROM and RAM placement; 28/28 `qbe-tests/` pass |
| cproc-side work | target entry + driver branch + `configure` case committed; runtime and link step written (§5) |

**It already works for the easy half.** Feeding cproc's IL through the QBE
target by hand, a C function with a loop, no globals and no calls computes the
right answer on the VM (verified today):

```sh
cproc-qbe < count.c > count.il          # frontend, default target
qbe -t artisa count.il > count.asm      # our backend
{ echo '#include "artisa.ruleset.asm"'; cat ../qbe-tests/stub.asm;
  grep -v '^#include' count.asm; } > full.asm
artvm asm full.asm --run                # r0 = 0x37 = 55
```

What is missing is the parts that make that a pipeline instead of a
concatenation: the target entry (§2), printing (§5), data (§4.1) and the
linker step (§5).

## 2. The cproc patch — three edits

### 2.1 `targ.c`: one `alltargs[]` entry

`struct target` is `name`, `typevalist`, `typewchar`, `signedchar` (`cc.h:355`).
`typevalist` is **dereferenced unconditionally** by `targinit()`
(`typeadjust(targ->typevalist, …)`), so it cannot be left null even though
there are no variadics.

```c
	{
		.name = "artisa",
		/* no variadics in v0; the field only has to be a valid
		 * type, and a void pointer matches what the target does */
		.typevalist = &(struct type){
			.kind = TYPEPOINTER, .prop = PROPSCALAR,
			.align = 8, .size = 8,
			.base = &typevoid,
		},
		.typewchar = &typeint,
		.signedchar = 1,
	},
```

`.signedchar = 1` matches x86_64 (and `int8_t`'s expectations); it is decision
§7.2.

### 2.2 `driver.c`: one branch

After the riscv64 arm (`driver.c:401`), before the `fatal`:

```c
	} else if (hasprefix(target, "artisa-")) {
		arch = "artisa";
		qbearch = "artisa";
	}
```

`arch` is the `-t` passed to `cproc-qbe` and must equal `.name` above;
`qbearch` is the `-t` passed to `qbe`. Both are `"artisa"` here — unlike the
host targets, the internal name and the backend name coincide.

### 2.3 `config.h`: a `configure` case (done)

`config.h` is gitignored and `configure` **fails on an unknown target**
(`configure:271`, "please create config.h manually"), so the build config has
to come from somewhere reproducible. **Implemented as a case in `configure`**
(§7.1):

```sh
./configure --target=artisa-unknown-elf --with-qbe=../qbe/qbe
make                                     # builds for artisa, not the host
```

The case defaults `--with-cpp` to the host `cpp`, defines `__artisa__`, and
fails if `--with-qbe` is missing, since a stock qbe has no `artisa` target.
`configure` overwrites `config.h`/`config.mk`, so the host build and the
artisa build are the same tree in two states, not two directories; `./configure`
with no arguments restores the host one.

The fields that matter:

| Field | Value | Note |
| ----- | ----- | ---- |
| `target[]` | `"artisa-unknown-elf"` | only `hasprefix(target,"artisa-")` is used |
| `startfiles[]`/`endfiles[]` | `{0}` | there is no linker |
| `preprocesscmd[]` | `cpp -undef` + the generic `-D`s | keep `__LP64__`, `__SIZEOF_LONG__=8`, `__STDC_ENDIAN_*`, `__FLT_EVAL_METHOD__=1`; drop `__x86_64__`; add `__artisa__` |
| `codegencmd[]` | `{QBE}` | the artisa-enabled qbe binary, e.g. `--with-qbe=/path/to/qbe` |
| `assemblecmd[]` | unused | left as the `artisa-unknown-elf-as` toolprefix default; never spawned, `-S` masks the stage off (`driver.c:601`) |
| `linkcmd[]` | unused | same, `artisa-unknown-elf-ld`: a stray `-c` or a link fails loudly instead of silently doing nothing |

Only `-S` (stop after codegen) is meaningful. `-c`, `-E` and plain linking
either hit the empty stages or produce things the target cannot use; do not
pretend otherwise.

## 3. Driving it

```sh
cproc -S -o prog.ql prog.c             # cpp | cproc-qbe | qbe -t artisa
cproc -emit-qbe -o prog.il prog.c      # frontend only, for debugging
alink.sh -r prog.ql                    # crt0 + prog + libc-min, then run it
```

`alink.sh -o image.asm` writes the image instead, and `< image.asm` goes
straight into `artvm asm`. `cproc` is named `cproc` until it is installed — the
target is built into it by `configure`, not chosen by the program name.

**Done (12-12-2026):** `./configure --target=artisa-unknown-elf
--with-qbe=/path/to/qbe && make`, then `./cproc -S -o prog.ql prog.c` runs
`cpp`, `cproc-qbe -t artisa`, `qbe -t artisa` and writes assembly; `../spike/qbe/prog.c`
assembled against a two-instruction stub leaves `r0 = 0x37` on the VM. `./runtests`
is 196/196 both before and after the patch, under either `config.h`.

**Done (13-12-2026):** `cproc-tests/build.sh count` compiles `count.c`, links it
with crt0 and libc-min and prints `55`. That is rung 4 of §6, the `count(10)`
program, compiled rather than concatenated by hand.

## 4. Blockers that are on the QBE side, not the cproc side

Fix these before expecting a real C program to run. All three are recorded in
`QBE_HANDOFF.md` §4.

### 4.1 Data emission

`qbe/emit.c`'s `emitdat()` is shared with the GAS targets and writes
`.data`/`.balign`/`.ascii`/`.byte`/`.quad`/`.fill`. ArtISA needs
`#d`/`#d8`/`#d16`/`#d32`/`#d64`/`#align` instead, so **any** string literal or
global currently produces text customasm rejects. Observed today:

```
$ qbe -t artisa str.il          # int first(void){ return "hi"[0]; }
.data
.balign 1
.Lstring.2:
	.ascii "hi\000"
...
```

cproc emits `data $name = align N { b …, l …, z <n>, }` (`qbe.c:1466`) for
every global, every string literal, and `__func__` (`qbe.c:674`). So this is
the first blocker for anything past arithmetic.

There is a second half to it, and it is a design question rather than a
translation: **labels are ROM offsets and ROM stores trap**, so a mutable
global cannot be a label reference. Both halves are now done (`QBE_HANDOFF.md`
§4): read-only data stays in ROM and is reached absolutely; writable data is
buffered into the `.data` blob, reached as `r29 + (datum - __data_start)`, and
copied there by crt0. The frontend marks which is which with
`section ".data"`/`".rodata"` and a `.ram` suffix on the symbol, because a
reference is emitted before the datum's section is known.

### 4.2 The duplicate `#include`

Every emitted file opens with `#include "artisa.ruleset.asm"`, and customasm
rejects a second bank definition (`error: duplicate bank 'rom'`), so the
compiler's output cannot simply be concatenated with a runtime file that has
its own include. The link step must keep exactly one, before any instruction or
data directive.

### 4.3 The C subset

Floats, structs/unions passed or returned by value, variadics, more than six
arguments, `alloca`/VLAs, and global initialisers that need a data section all
`die()` in the backend today rather than miscompiling. cproc will happily
compile them, so the artisa test programs have to stay inside the subset until
each is implemented — deliberately, not by accident.

### 4.4 A call whose result is discarded (fixed 13-12-2026)

The first real C program (`print_int(count(10))`) aborted in QBE with
`spill.c:439: Assertion 't >= Tmp0 && "dead reg"'`. The bug was in
`qbe/artisa/abi.c`: `selcall` emitted the `copy %ret, r0` only when the call's
result was used, but `spill.c` finds the window in which a call's argument
registers (r10–r15) are live in the run of register copies *after* the call
(`dopm()`, keyed on `(i-1)->op == Ocall`). No copy, no live set, assert. Every
other target emits that copy unconditionally into `i1->to`, which is `R` when
the result is discarded and makes the emitter write nothing.

One-line shape of the fix — the copy and the `cty |= 1` return bit are now
outside the `if (!req(i1->to, R))`. It is staging in `qbe/artisa/abi.c`, not
committed yet.

## 5. The runtime — `FEASIBILITY.md` §4, `QBE_HANDOFF.md` §8

### 5.1 crt0 — `runtime/crt0.asm`

**Written**, and it is the file below. Must be the first word of the image (PC
starts at 0), so `alink.sh` puts it there. The VM already seeds `r31` one past
RAM; `r29` (data base) and `r30` (stdout) are ours to set (`FEASIBILITY.md`
§5.1):

```asm
#include "artisa.ruleset.asm"

__start:
	ldi r29, #1
	shli r29, #56
	addi r29, #0x10000      ; r29 = 0x0100_0000_0001_0000: data at 64 KiB in
	ldi r30, #2
	shli r30, #56           ; r30 = 0x0200_0000_0000_0000: stdout
	jlw main                ; LR = the hlt below
	hlt
```

`main`'s return value is left in `r0`, which is where the state dump shows it;
there is no exit status to pass. `.bss` zeroing and the copy of initialised
data belong here too, once §4.1 is decided.

### 5.2 putchar and print_int — `runtime/libc-min.asm`

**Written.** `putchar` is one instruction on this ISA:

```asm
putchar:                    ; int putchar(int c)
	wmb r10, [r30]
	mov r0, r10
	rtl
```

`print_int` (needed for any human-readable test) is a divide-by-10 loop: find
the largest power of ten not above the value, then one `div` per digit, which
gives the quotient and the remainder at once (`div` writes `rs2`,
`ISA_PROPOSAL`/`MANUAL` §6.5). Two things the first version got wrong and this
one does not:

- it is the **unsigned** `div`. The sign is taken off with `sub`, and from there
the value is unsigned, so i64::MIN prints as `-9223372036854775808` instead of
the nonsense a signed `divs` produces on its wrapped magnitude.
- the zero case is tested before the power search, because the search would
  leave `p == 1` and print nothing.

`puts`, `memcpy`, `memset`, `strlen` can be written in assembly just as easily
and in C later, once C can compile string literals — `puts` for the same reason
as the data section (§4.1), the others because nothing needs them yet.

### 5.3 The link step — `alink.sh`

**Written**, as a standalone script (the shape `qbe-tests/build.sh` already
uses). It is the only place that knows the image layout:

1. crt0 first, then the compiled function(s), then the runtime;
2. exactly one `#include` at the top (drop the others);
3. duplicate-label check, naming both files;
4. `-r` runs `artvm asm`, drops the banner and everything from
   `----- Final CPU State -----`, and the trailing blank lines artvm leaves
   before the dump — so what comes back is exactly what the program wrote
   (`FEASIBILITY.md` §8).

Two translation units do not link: QBE numbers its local labels per input file
(`.L1`, `.L2`, … — in cproc's output `.Lbb2`, `.Lbb3`, …), so a second `.ql`
collides on the first branch. The duplicate check reports it; namespacing the
labels is the real fix, later.

## 6. Verification ladder

Each rung is testable on its own; the first two do not need the cproc patch.

| # | Step | Done when |
| - | ---- | --------- |
| 0 | `cproc-qbe < f.c \| qbe -t artisa \| stub` | `count(10)` leaves 55 in `r0` — **already true**, see §1 |
| 1 | `make && make check` after the patch | **done**: 196/196 before and after |
| 2 | `cproc-artisa -S -o f.ql f.c` | **done**: three stages, `-t artisa`, assembly written |
| 3 | crt0 + `putchar` + `print_int` | **done**: `cproc-tests/build.sh` runs the whole chain on the VM |
| 4 | `printf`-free C program prints `55` (rung 6 of the QBE ladder) | **done**: `cproc-tests/build.sh count` prints exactly `55\n` |

## 7. Open decisions

1. **`config.h`** — **decided: a `configure` case** (reproducible; `configure`
   must be taught the target anyway, and every other target does it this way).
   The artisa case defaults `--with-cpp=cpp` to the host preprocessor and
   *requires* `--with-qbe`, because a stock qbe has no `artisa` target. The
   committed-template alternative is dropped unless someone objects.
2. **`char` signedness** (`.signedchar`): **decided: 1**, like x86_64. The
   ISA has both `rmb` (zero-extend) and `rmbs` (sign-extend), so the choice is
   the frontend's alone and either works; 1 is what `int8_t` expects.
3. **Data model**: **decided: read-only data in ROM, mutable data at the `r29`
   base** — and both halves are implemented. ROM data is addressed absolutely;
   writable data is one contiguous blob copied to `r29` by crt0 and reached as
   `r29 + (datum - __data_start)`. cproc marks mutability (`section
   ".data"`/`".rodata"` plus a `.ram` name suffix, since a reference precedes
   the datum in the IL); see `QBE_HANDOFF.md` §4.
4. **Where the "linker" lives**: **decided: a standalone `alink.sh`**, the
   shape `qbe-tests/` uses. cproc's LINK stage expects object files to hand to
   a linker and there are none, so it is not a candidate; a Makefile target can
   wrap the script later if it earns its keep.

## 8. Reproduce the current state

From the repository root (`artisa-c/`, with `cproc/` and `qbe/` as submodules):

```sh
make                                                # qbe, then cproc for artisa
make check                                          # 25 + 196 + count.c = 55
```

Piece by piece:

```sh
cd cproc && ./cproc -emit-qbe -o /tmp/x.il test/add-int-pointer.c \
  && diff -u test/add-int-pointer.qbe /tmp/x.il    # frontend OK
./runtests                                          # 196/196, the baseline
cd ../qbe && ./qbe -t artisa /tmp/x.il              # the backend side
cd ../qbe-tests && ./dt.py                          # 28/28 on the VM
```

End to end, the whole point of the tree:

```sh
./cproc-tests/build.sh count                        # 55
./cproc-tests/build.sh hello                        # hello, ROM
```

`cproc-tests/build.sh` is `cproc -S` → `alink.sh -r`, so it needs a `cproc`
configured for artisa and an `artvm` at `../artvm/target/release/artvm` (or
`ARTVM=`). The driver is `cproc/cproc`: the target is built in by `configure`,
not chosen by the program's name.

Current git state of both trees is in `QBE_HANDOFF.md` §1; both sides are
pushed (`qbe` `bbf888f`, `cproc` `42d09ce`, branch `artisa`); the RAM half of the
data model is `qbe` `89c4e64` and `cproc` `4f60af1`, local.
