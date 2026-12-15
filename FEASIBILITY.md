# Feasibility study — a minimal C compiler + runtime for ArtISA/ArtVM

Status: study, and it holds — but the route changed. A small C toolchain can target
ArtISA; the frontend and optimiser now come from QBE + cproc
(`BACKENDS.md` §7), so this document's ongoing value is the runtime, the memory
map, the calling convention and the acceptance tests, not the parser.
Verified against `artvm 2.0.1` on Saturday, 12 December 2026; the ISA has since
moved to **`artvm 2.1.0`**, which landed the changes this study asked for, and
then **`artvm 3.0.0`**, which added the f-bank (f0–f31, f64 only) the toolchain
now uses. Rows and paragraphs marked 2.0.1 are the original analysis, kept as
the reason the ISA looks the way it does now.
Ground truth remains `../artvm/src/instruction.rs` (encoding) and
`../artvm/src/cpu.rs` (behaviour); where this document disagrees with them, they win.

---

## 1. The question

Can a *small* C toolchain target ArtISA without touching the VM — a compiler that
turns a C subset into `.artim` images, plus the startup/runtime that makes those
images behave like C programs?

**Answer: yes, and the risky parts are already proven on the real VM.** Three
hand-written spikes in `spike/` assemble and run:

| Spike | Proves | Result |
| ----- | ------ | ------ |
| `spike/compiler_output.asm` | frames, recursion, globals in RAM, `divs`, signed compare, `putchar`/`print_int` | prints `55` |
| `spike/cmp_test.asm` | signed **and** unsigned `<` are correct at the sign boundary without a compare instruction | prints `ABCDEF` |
| `spike/str_test.asm` | string literal in ROM, label-as-immediate, byte walk, nested call with LR save | prints `Hello, ROM!` |

Reproduce:

```sh
cd spike
artvm asm compiler_output.asm --run
artvm asm cmp_test.asm --run
artvm asm str_test.asm --run
```

That is the whole feasibility claim: the ISA is missing conveniences, not
capabilities. Every gap has a bounded workaround, and the two that carry real
miscompile risk (ordering comparison, argument passing across calls) are
measured below.

---

## 2. What the VM gives us, and what it charges for it

These numbers drive every design decision, so they are worth knowing cold.

| Resource | Reality | Consequence for a compiler |
| -------- | ------- | -------------------------- |
| Registers | 32 × 64-bit, all ordinary | No register classes; `r31` is only a convention |
| `PC` | 64-bit, **address of the current instruction** | Relative jumps count from themselves; no `+4` bias |
| `LR` | **one** 64-bit slot | Any function that itself calls must spill its incoming LR first |
| ALU immediates | signed 19-bit, ±262,143 | Small constants are one instruction; `ori` makes a 64-bit constant 7 words (`artvm 2.1.0`), not the ~20–30 this table first estimated |
| Memory operand | signed 12-bit byte count, ±2,048 | Frame slots and struct fields beyond ±2 KiB need a computed base |
| Conditional jumps | signed 19-bit **words**, ±1 MiB | Fine for any realistic function |
| Unconditional jumps | signed 24-bit **words**, ±32 MiB | Fine for the whole image |
| Code/data address via `ldi #label` | 19-bit signed; `lpc rd, #(label - $)` is PC-relative (2.1.0) | Both are limited to ±256 KiB. The compiler uses neither: `emitaddr` builds absolute `ldi`+`shli`+`addi` (3 words, all 64 MiB) because `lpc`'s field is *masked*, so a 256–512 KiB delta assembles into a wrong address. See `QBE_README.md` §3.4 |
| ROM | 64 MiB at tag `0x00`, immutable, executable | Code, string literals, read-only data |
| RAM | 256 MiB at tag `0x01`, read/write/executable | Globals, stack, heap |
| MMIO | tag `0x02`, slot 0 = stdout | First byte of any write prints a character |
| Alignment | fetch 4, `rmd/wmd` 8, `rmh` 2, byte 1 | Misaligned = `MisalignedAccess` trap, not a slow path |
| Compare | `cmp`/`cmps`/`fcmp` write −1/0/+1 (2.1.0); still no flags, no carry | Branch on the result, or `shrsi #63` for a C 0/1. §6.3 is the 2.0.1 workaround, kept as history |
| Division | `divs rd, rs1, rs2`: quotient → `rd`, remainder → `rs2`, dividend is `rd` | Division and modulo come free, once you learn the operand order |
| Syscalls / stdin / exit code | none | `hlt` is the only exit; stdout only |
| Traps | first one ends the run, carries no PC | Debugging is the state dump + `-c` bisect |

Two facts that look like trivia but shape the design:

- **A label is a ROM byte offset, i.e. an address with region tag 0.** So
  `ldi rd, #msg` is a valid pointer — as long as `msg` is below 256 KiB, which
  is why the compiler does not use it (see the table row above).
- **A RAM address cannot be written as an immediate.** The tag byte `0x01` is
  above the 19-bit window, so the runtime builds `0x0100_…` with
  `ldi` + `shli #56` and keeps it in a register.

---

## 3. The pipeline: no object files, no linker

ArtVM loads exactly one packed image produced by its embedded `customasm`.
There is no object format, no relocation table, no symbol table, and no linker
to add one. Fighting that is the wrong move; the assembler already is the
linker, for one image.

```mermaid
flowchart LR
  A[.c files] --> B[frontend]
  B --> C[AST]
  C --> D[codegen]
  D --> E[one .asm]
  R[runtime .asm] --> E
  E --> F[artvm asm]
  F --> G[.artim]
  G --> H[artvm run]
```

Consequences:

- **Emit assembly text, not bytes.** The assembler places labels, aligns data,
  resolves expressions and packs the container. A byte emitter would reimplement
  all of it and lose diagnostics.
- **One translation unit per image.** Naming is only a prefix (`_foo` for C
  `foo`), because there is no separate compilation. Multiple `.c` inputs are
  concatenated by the compiler.
- **`#include "artisa.ruleset.asm"` must be the first line** of the emitted file.
  The embedded ruleset always wins, so the compiler and VM cannot disagree about
  the encoding.
- **No incremental builds.** Fine at toy scale.

This is exactly the "emit customasm text" strategy `../artvm/FUTURE.md` §8
already recommends for a Rust backend. The difference is only the frontend.

---

## 4. What "C runtime" means here

A normal hosted C runtime is `crt0` + libc + an OS. There is no OS, so the
runtime shrinks to three pieces:

| Piece | Contents | Language |
| ----- | -------- | -------- |
| **crt0** | entry at image offset 0: set stdout port, set data base, zero `.bss`, call `main`, `hlt` | assembly (must be first, raw control) |
| **compiler support** | constant loading, `__lt_s`/`__lt_u` if emitted as calls, shift count mask | assembly, emitted by the compiler |
| **libc-min** | `putchar`, `puts`, `print_int`, `malloc`, `free`, `strlen`, `memcpy`, `memset`, `/` and `%` | C once the compiler can compile it; assembly for bootstrapping (the landed set is assembly) |

There is no `printf` (variadics), `malloc`/`free` landed as minimal assembly routines for v0, no `atoi`, no files. Input
exists only through `artvm run -f PATH`, which the program reads as an MMIO
device — a file API, not stdio.

`exit(status)` and `main`'s return value cannot become the process exit code:
the host only sees `hlt` (exit 0) or a trap (exit 1). The runtime leaves the
status in a register so the state dump shows it — `main`'s value is already in
`r0`. The bundled tests' habit of writing `r30` is a hand-written-program
convention; §5.2 gives that register the stdout port.

---

## 5. The two decisions that are expensive to change

Everything else can evolve; these two shape every line of codegen, so they
should be settled before milestone 2.

### 5.1 Memory layout

| Region | Contents | Address |
| ------ | -------- | ------- |
| ROM | code, string literals, `const` data | tag `0x00`, labels are offsets |
| RAM low | `.data` + `.bss` | tag `0x01`, offset `0x0001_0000` (64 KiB in) |
| RAM high | stack, grows down | `r31` starts at `0x0100_0000_1000_0000` (one past RAM) |
| RAM middle | future bump heap | between data end and stack |

The data base lives in a reserved register, `r29` (`r28` in the spikes):
`ldi r29, #1; shli r29, #56; addi r29, #0x10000`.
A global at offset `k` is `[r29, #k]` while `k` fits the 12-bit memory window;
past ±2,048 the compiler materialises `r29 + k` in a scratch register first.
Stack and data collision is unchecked — the ISA has no guard, so neither does
the runtime in v0.

**Decided and implemented (13-12-2026): this layout, i.e. the hybrid data
model** — read-only data in ROM, mutable data in RAM low. A datum's offset
from `r29` is the label delta `datum - __data_start`, which the assembler
computes, so the emitter needs no RAM layout at code-emission time; crt0 copies
the one contiguous `.data` blob there with a word loop. **RAM boots zeroed**
(`artvm/src/memory.rs` maps `vec![0; ram_size]`), so `.bss` needs no zeroing, and
because `r29` is at a fixed address every `&datum` is a compile-time constant —
no start-up relocations. `QBE_README.md` §3.6 has the details, including why the
frontend has to mark what is writable.

### 5.2 Calling convention (implemented, frozen in `artisa/targ.c`)

Implemented (13-12-2026) by QBE's `artisa` target and cproc's target entry; the
layout below is what `targ.c` actually sets. The register file is laid out to
QBE's model: one contiguous allocatable range from the bottom, with every
fixed-purpose register at the top and excluded by `rglob`. The float bank was
added on 15-12-2026 (`artvm 3`): only f64 exists, so C `float` aliases `double`.

| Item | Implemented |
| ---- | ----------- |
| Value width | `long`/pointer = 64-bit; `int` = 32-bit in a 64-bit register, sign-extended (`sxtw`/`uxtw` where observed, §9.2); `char` = 8-bit; `double`/`float` = 64-bit IEEE |
| Arguments | integers `r10`–`r15`, doubles `f10`–`f15`, independent banks; **more than six total is an error** |
| Return value | `r0`, or `f0` for a double |
| Caller-saved | `r0`–`r15`, `f0`–`f15` |
| Callee-saved | `r16`–`r27` (12), `f16`–`f30` (15) — the compiler saves what a function uses |
| Reserved | `r28` integer scratch, `f31` float scratch, `r29` data base, `r30` stdout port, `r31` stack pointer |
| Stack | `r31` points at the top occupied 8-byte slot, grows down, always 8-aligned |
| Frame | `wlr [r31, #-8]!` on entry, locals below, `rlr [r31], #8` before `rtl` |

#### Register file, in full

All 32 integer registers and the 31 allocatable float registers, so nothing is
left unaccounted for:

| Registers | Role | QBE `Target` |
| --------- | ---- | ------------ |
| `r0` | return value, and clobbered by any call | in `ngpr`, in `rsave` |
| `r1`–`r9` | scratch, caller-saved | in `ngpr`, in `rsave` |
| `r10`–`r15` | integer arguments 1–6 | `argregs`, in `rsave` |
| `r16`–`r27` | callee-saved (12) | in `ngpr`, not in `rsave` |
| `r28` | emitter integer scratch | in `rglob`, never allocated |
| `r29` | data base — crt0 writes once, everything else reads | `rglob`, never allocated |
| `r30` | stdout port — crt0 writes once, everything else reads | `rglob`, never allocated |
| `r31` | stack pointer | `rglob`, never allocated |
| `f0` | double return value | in `nfpr`, in `rsave` |
| `f1`–`f9` | scratch, caller-saved | in `nfpr`, in `rsave` |
| `f10`–`f15` | double arguments 1–6 | `argregs`, in `rsave` |
| `f16`–`f30` | callee-saved (15) | in `nfpr`, not in `rsave` |
| `f31` | emitter float scratch | outside the enum, never allocated |

QBE allocates contiguous ranges from `gpr0` and `fpr0`, and `rsave` alone decides
caller-saved against callee-saved; `rglob` keeps `r28`–`r31` out of the integer
allocator. QBE's register values are 1..63 (`Tmp0` = 64 is the first temporary),
so 32 integer + 31 float registers exhaust the window: f31 keeps its hardware
number as the emitter's float scratch instead of entering the allocator. The
allocation is therefore `ngpr = 32`, `nfpr = 31`, and `nrsave = {16, 16}`.

```c
.gpr0   = R0,
.ngpr   = NGPR,                            /* 32: r0..r31; r28-r31 via rglob */
.fpr0   = F0,
.nfpr   = NFPR,                            /* 31: f0..f30; f31 is scratch */
.rglob  = BIT(R28) | BIT(R29) | BIT(R30) | BIT(R31),
.nrglob = 4,
.rsave  = artisa_rsave,                    /* R0..R15 then F0..F15, then -1 */
.nrsave = {NGPS, NFPS},                    /* {16, 16} caller-save GPRs, FPRs */
```

#### Consequences worth stating

- **`r30` is the stdout port, so it is no longer a status register.** The bundled
examples report through `r30` (`MANUAL.md` §10.5), but a compiled program leaves
`main`'s value in `r0` and the dump shows it there, so crt0 needs no extra move.
Hand-written tests are unaffected — `ldi r30, #code; hlt` still works, it just emits
one byte to stdout before halting, so a test that parses stdout should report
through another register.
- **The data base moved from `r28` to `r29`.** The spikes used `r28`; the ABI fixes
it at `r29` so the allocatable range stays contiguous. Nothing else depends on the
number.
- **Scratch registers are not generic allocatable registers.** `r28` is in `rglob`
  so the allocator leaves it alone; `f31` sits outside the enum and the 63-register
  window. Both are used for constant materialisation, frame offsets and two-address
  staging. Do *not* put a scratch in `rglob` without a reason like r28's: `rglob`
  means "holds a value for the whole function", the opposite of a scratch's job.

Only f64 exists on the machine, so the backend accepts QBE `Kd` and rejects `Ks`
by name; cproc's `floatisdouble` flag makes C `float` name `double`. The details
are in `QBE_README.md` §3.8 and `CPROC_README.md` §5.

Verified against QBE **`v1.3`** after checking the tree out at the tag: `all.h:47-54`
declares `gpr0`, `ngpr`, `rglob`, `nrglob`, `rsave` and `nrsave[2]` exactly as used
above, and `rv64/targ.c:25` sets `.rglob = RGLOB` with `.nrglob = 5`. There is no
`rclob` field in `Target` — the `*_rclob` arrays in `arm64/targ.c` and
`rv64/targ.c` exist only to be size-asserted and are otherwise unused, so they are a
leftover rather than a knob. `rv64`'s `NGPR = RA - T0 + 1` is the precedent for
sizing `ngpr` by the register enum's layout rather than by the allocatable count.

Three rules fall out of the ISA and are not optional:

1. **Push LR in every function that can reach a call.** `LR` is one slot;
   a nested call overwrites it. Pushing at entry also means expressions may call
   helpers freely — the live link is in the frame, and the epilogue restores it.
2. **Evaluate arguments onto the stack, then load `r10`–`r15` at the call.**
   `f(g(1), h(2))` must not lose the first result when `h` clobbers `r10`–`r15`.
3. **Anything live across a call goes on the stack.** `r0` is both the
   expression accumulator and the return value, so a call in the middle of an
   expression overwrites it by design; the naive stack machine already honours
   this because it pushes the left operand before evaluating the right.

---

## 6. Code generation: correct first, clever never

### 6.1 The model

A naive stack machine, in the spirit of chibicc:

- Every expression evaluates to a value in `r0`.
- Binary operators push the left value on the `r31` stack, evaluate the right,
  pop the left, apply the op into the left, move the result to `r0`.
- Locals are frame slots addressed as `[r31, #off]`; globals as `[r29, #off]`.
- No register allocator, no peephole pass, no optimisation in v0.

This is deliberately dumb. It costs instructions (the cycle budget is 2³⁰ by
default) and it costs **image bytes**, which is the real constraint — though no
longer a hard 256 KiB one: addressing is absolute now, so an image can grow to
all 64 MiB of ROM and the size shows up as code density, not as a ceiling.

The two-address ISA adds one wrinkle: `add rd, rs` is `rd += rs`. When the
destination is not already a source, emit a `mov` first; when it is, skip it.
`mul`/`muls`/`div`/`divs` additionally write `rs2` with a second result.

### 6.2 Constants

`ldi rd, #imm19` reaches only ±262,143. Everything wider is emitted as a chunked
shift/or build-up, one 19-bit chunk at a time, using `ori` so no scratch register is
needed (`artvm 2.1.0`):

```
ldi  r0, #top_chunk      ; first chunk
shli r0, #19             ; repeat per chunk
ori  r0, #chunk
```

That is 3 words for a full 32-bit constant (19 + 13 bits) and 7 for a full 64-bit
one (4 chunks) — not the "20–30 instructions" this study first estimated, which
predated `ori`. Wide literals are rare either way, and addresses use a dedicated
3-word form: `ldi #(sym>>8)`, `shli #8`, `addi #(sym&0xff)`, which reaches all
64 MiB (`QBE_README.md` §3.4). A RAM address is the `r29` base plus an offset.

### 6.3 Ordering comparison — the hole that `cmps` closed

> **Not current.** As of `artvm 2.1.0`, ordering is one instruction:
> `cmps rd, a, b` then `jlz`/`jgz`/`jez`. The sequence below is kept for two
> reasons: it is what the ISA had to do without a compare, and
> `spike/cmp_test.asm` still measures it as the correctness reference for the
> sign boundary.

There was no compare instruction and no carry flag, which forced this. `sub` +
`jlz` is exact for **equality** and wrong for **ordering**: `i64::MIN - 1` and
`0 - 0x8000_0000_0000_0001` both wrap to a positive difference.

The correct overflow-aware comparison is nine instructions, and it is
**measured correct** in `spike/cmp_test.asm` for all six sign-boundary cases:

```
; r0 = (r0 < r1) signed, result all-ones (true) / 0 (false)
mov   r2, r0
xor   r2, r1
shrsi r2, #63        ; r2 = all-ones when the sign bits differ
mov   r3, r0
sub   r3, r1
shrsi r3, #63        ; r3 = sign(a - b)
mov   r4, r0
shrsi r4, #63        ; r4 = sign(a)
jez   r2, .same
mov   r3, r4         ; signs differ: a < b iff a is negative
.same:
mov   r0, r3
```

Unsigned `<` is the same shape with one change: when the sign bits differ, `a`
is below `b` iff **a's sign bit is 0**, so `not r4` replaces `mov r3, r4`.
`<=`, `>`, `>=` are the same routine with operands swapped or the result
negated. Cost: 9 instructions inline, or 2 + 9 as a `jlw` helper. Either is
acceptable; inline keeps code simple, a helper keeps image size down.

### 6.4 Division, modulo, shifts

- `divs rd, rs1, rs2`: **dividend is `rd`**, divisor is `rs1`, quotient ends in
  `rd`, remainder in `rs2`. So `a / b` and `a % b` are one instruction if both
  results are wanted, otherwise two (the second recomputes) or a small helper.
- A zero divisor yields 0 in both destinations instead of trapping. C says
  undefined; accept it and document. `i64::MIN / -1` wraps instead of trapping.
- Variable shifts (`shl rd, rs`) trap `IllegalOperand` above 63. C also calls
  that undefined, but a compiler should mask the count with 63 before shifting
  — one `ldi` + `and` — rather than let a legal-looking C program self-destruct.
- Masks and constant chunks: `andi`/`ori`/`xori` take an immediate as of
  `artvm 2.1.0`, so `andi rd, #mask` is one word with no scratch register.
  (Before that it was `ldi rT, #mask; and rd, rT`, a cost this section used to
  carry.)

### 6.5 The C subset for v0

Chosen so every feature has a direct lowering and nothing needs a library that
does not exist yet.

**In:** `long` (64-bit), `int` (32-bit, C's own — §9.2), `char`, `unsigned`,
pointers, arrays, `void`, functions (≤6 args), recursion, `if`/`else`,
`while`/`for`/`do`, `return`, `break`/`continue`, blocks and declarations,
arithmetic and bitwise operators, assignment operators, `++`/`--`, unary
`* & - + ! ~`, comparisons, `&&`/`||`, ternary, `sizeof`, casts between
integer/pointer types, string literals, global and local variables, `char`
buffers.

**Out of v0 (each is a later milestone, not a redesign):** floats (later
landed, see the f-bank note above), `struct`/`union`, `switch`, function
pointers, variadics, the preprocessor, initialised aggregates, `malloc` (later
landed as a runtime routine), more
than six arguments, and `short`.

`struct` is the most likely early addition. It is cheap *if* the compiler
enforces natural alignment: the VM traps on an 8-byte access at a non-8-aligned
address, so a packed layout is not "slow", it is broken. `struct { char c; long
x; }` must put `x` at offset 8.

---

## 7. Risks, ranked by what they cost to discover late

| # | Risk | Severity | Mitigation / evidence |
| - | ---- | -------- | --------------------- |
| 1 | ~~Ordering comparison silently wrong at the sign boundary~~ | **closed** in 2.1.0 — `cmps` does `i64::cmp` in the VM | Was **high**, a miscompile rather than a crash. The nine-instruction workaround is still proven by `cmp_test.asm` |
| 2 | Argument evaluation loses an earlier argument across a call | **high** | Evaluate onto the stack, pop into `r10`–`r15` at the call; test `f(g(1), h(2))` |
| 3 | Image exceeds 256 KiB because every address is `ldi #label` | low — resolved | `lpc`/`ldi` are no longer used for addresses: `emitaddr` is absolute in 3 words and reaches 64 MiB, so image size is no longer capped (and `lpc` was never a safe alternative — its masked field turns a 256–512 KiB delta into a wrong address) |
| 4 | Writable global placed in ROM by accident | medium | Labels are ROM; all mutable state goes through `r29` with an explicit RAM offset |
| 5 | Misaligned 8-byte access from struct/array layout | medium | Natural alignment; never fold four `wmb` into one `wmd`; `char` arrays stay byte-only |
| 6 | Frame offsets beyond ±2,048 | low-medium | Compute a base register for large frames; cap v0 frames and diagnose |
| 7 | Variable shift count > 63 traps | low | Mask with 63 before `shl`/`shr`/`shrs` |
| 8 | ~~`int` being 64-bit surprises C source~~ | **closed** — `int` stays C's 32 bits (§9.2) | — |
| 9 | Traps give no PC | low (debug pain) | State dump + `-c N` bisect; emit labels in comments so a dump address can be mapped by hand |
| 10 | No stdin | product-level, not technical | File input via `-f`; accept that interactive C programs are out of scope |

---

## 8. Milestones

Each is independently demonstrable, and the order front-loads the things that
would invalidate the design.

> **Route note.** With QBE + cproc chosen (`BACKENDS.md` §7), milestones 1–2 are
> replaced by the QBE `artisa` target spike — cproc supplies the tokenizer, parser
> and type checker. Milestones 3–8 stand unchanged: they describe the runtime and
> the acceptance tests, not who writes the frontend.

| # | Deliverable | Done when |
| - | ----------- | --------- |
| 0 | This study + spikes | three spikes run on `artvm` (done) |
| 1 | Tokenizer + parser for straight-line `main`, AST dump | parses `return 42;` and prints an AST |
| 2 | Codegen + crt0 for `main` returning a constant | dump shows the value in `r0` |
| 3 | `putchar`/`print_int` + integer expressions | prints a computed number |
| 4 | Locals, comparison, `if`/`while`/`for` | `sum(10) == 55` compiled from C |
| 5 | Functions, args, recursion, frames; freeze the ABI | recursive factorial from C |
| 6 | Globals, `.bss`, pointers, arrays, string literals | `strlen`/`puts` from C |
| 7 | `char`, casts, `sizeof`, shift masking | byte buffer program |
| 8 | Test harness + differential tests vs host `gcc` | supported programs agree on stdout |

Differential testing is the highest-value item in the list: compile the same
`long`-only program for the host and for ArtVM, compare stdout. It catches
codegen bugs that example programs miss.

Test harness shape (the banner and dump are on stdout):

```sh
artvm asm prog.asm -o prog.artim
artvm run prog.artim \
  | sed '1d' \
  | sed '/^----- Final CPU State -----$/,$d'
```

---

## 9. Open decisions for you

These are the ones I would not choose unilaterally, because changing them later
means rewriting code that depends on them.

1. **Implementation language.** Python gets a working parser+codegen fastest and
   is easiest to debug; Rust matches `artvm`, gives a typed AST, and is the
   language you are already learning, at the cost of more friction before the
   first program runs. TypeScript is the middle option. My pick: **Python for
   v0**, port only if the project outlives the learning goal. *If you take the
   backend-only route in `BACKENDS.md`, this decision is replaced by choosing the
   host compiler (QBE+cproc or VCC), and the language is C either way.*
   **Settled 12-12-2026: QBE + cproc**, so the implementation language is C and
   this item is closed.
2. **`int` width — settled: 32-bit, cproc unpatched.** cproc's `type.c` fixes
   `int` at 4 bytes, so this was never "64-bit versus 32-bit" as an ISA question:
   it is "emulate `w` in isel" versus "patch `typeint` to 8". Following C is the
   decision, so `int` stays 4 bytes and `sizeof(int)` stays 4.

   The cost is small, because most 32-bit work is already exact:

   | Operation | Extension needed? |
   | --------- | ----------------- |
   | `rmws` load, `wmw` store | no — the load sign-extends, the store takes the low 32 bits |
   | `add`/`sub`/`and`/`or`/`xor`/`mul` (low half) | no — correct mod 2³², stale bits kept above |
   | compare, div/rem, arithmetic shift, widening conversion | yes — `sxtw`/`uxtw` |

   The reason to reject the patch is not cost but correctness: `typeint = 8` gives
   `sizeof(int) == 8`, changes integer promotions, and is a fork re-applied at every
   cproc update — a larger deviation from C than a few two-word sequences that C's
   own semantics require.

   Two things that look relevant and are not: 32-bit halves `int` array and struct
   size, which does not matter at 256 MiB of RAM; and the 19-bit immediate costs
   extra words for a wide literal of *either* width (3 words for a full 32-bit
   constant, ~7 for 64-bit), so it does not favour one. The address case is
   settled separately and cheaply: absolute `ldi`+`shli`+`addi` in 3 words
   covers 64 MiB and does not depend on the immediate window at all. Keep v0
   test programs on `long`/`long long` while the backend comes up, so isel is
   exercised on one width first.
3. **Runtime in assembly or C.** crt0 must be assembly; `memcpy`/`strlen` are
   nicer in C but create a bootstrap dependency. My pick: **crt0 + helpers in
   assembly, libc in C once milestone 5 passes**.
4. **Comparison inline or as helper calls.** Inline is simpler to generate and
   debug; calls keep images smaller. My pick: **inline first**, measure, extract
   if size becomes the limit.
5. **Where the compiler lives.** This folder (`artisa-c/`) as a sibling of
   `artvm/`, or inside `artvm/` as a workspace member. My pick: **stay
   siblings** — the VM is ground truth and should not be modified to make the
   compiler's life easier.

---

## 10. Non-goals

- No frontend from scratch *if* an existing one can be reused: the backend-only
  route is surveyed in [`BACKENDS.md`](BACKENDS.md).
- No LLVM target, no `rustc_codegen_artisa`, no port of tcc/lcc as a *from-scratch*
  effort. Those are months, not milestones, and `FUTURE.md` already rejected the
  LLVM route. (Reusing an existing frontend through a small target is a different
  proposition, and is what `BACKENDS.md` evaluates.)
- No object format, linker, relocations, or debug info.
- No optimisation pass in v0.
- No change to the VM or the ISA from the compiler side. A1–A3 landed in `artvm
  2.1.0` before any backend code, so the backend may emit `cmp`/`cmps`
  and `andi`/`ori`/`xori` directly. It still must not
  require an ISA change that does not exist — fused compare-and-branch is the
  live example (`ISA_PROPOSAL.md` §7).
- No hosted C: no OS, no threads, no files as `FILE*`, no `printf`.

---

## 11. Bottom line

The ISA is a workable compiler target. It has no 64-bit immediate, no stack pointer
and no linker, and each of those has a known, bounded workaround. The two that
could have sunk the idea — ordering comparison and argument passing across calls —
are demonstrated working on the real machine in `spike/`, and the first has since
become one instruction (`cmps`, `artvm 2.1.0`).

The smallest honest v0 is: **a naive stack-machine codegen for 64-bit-integer
C with functions, locals, globals, pointers, arrays and a hand-written crt0,
emitting customasm text.** That is a few thousand lines, eight milestones, and
no dependency on anything outside this folder and `artvm`.

That is the from-scratch shape, and it was superseded: QBE + cproc supplies the
frontend and the optimiser, so what remains here is the runtime — `crt0`, the
memory map, `putchar`/`puts`/`memcpy`, the concatenate-as-link script — plus one
QBE target. Those are the same tasks either way; the compiler choice only removes
the frontend.

Several of those milestones are cheaper because the ISA grew that small set first.
[`ISA_PROPOSAL.md`](ISA_PROPOSAL.md)'s `cmp`/`cmps`, `lpc rd, #imm19` and
`andi`/`ori`/`xori` landed as `artvm 2.1.0`, along with `sxtw`/`uxtw` as ruleset
macros.
