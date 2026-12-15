# Backend-only routes: which existing C compiler can grow an ArtISA target?

Status: survey, and the choice is made — **QBE + cproc**, now implemented in
`artisa-c` (see `FUTURE.md`; the survey's 12-12-2026 facts are kept as the reason
the stack was chosen). Neither tree was patched when this survey was written;
§8 is the original next-step sketch.
Pinned for the backend work: **QBE `v1.3`** (tag, checked out and built here) and
**cproc `d1c53dd`**. cproc publishes no tags — `git tag` is empty, only branches —
so its commit hash is the pin, which gives the same reproducibility.
Checked 12-12-2026. Versions and dates below were read off the projects that day;
ISA facts are from `artvm 2.0.1` unless marked, and §2.1 records what `artvm 2.1.0`
changed under this survey's feet.

Companion to `FEASIBILITY.md`, which covers writing a compiler from scratch. This
document assumes the opposite: keep an existing C frontend, write only the
machine-dependent half.

---

## 1. The requirement, stated as a filter

A candidate must:

1. **Have a real C frontend already** (preprocessor, parser, type checker) so the work
   is backend-only.
2. **Separate its backend cleanly enough to add a target without forking the frontend.**
3. **Be 64-bit capable.** ArtISA has 64-bit registers, 64-bit pointers and no 32-bit ALU.
4. **Target a machine with no OS**, or at least not require one to generate code.
5. **Emit assembly text**, because the only assembler that understands ArtISA is
   `customasm` inside `artvm asm`. Emitting ELF objects is useless here.
6. **Be small enough to read.** LLVM fails this before anything else.

Two things do **not** filter candidates, because they are work either way:

- **No linker.** Every compiler below expects a per-TU object + linker. For ArtISA the
  replacement is: concatenate the emitted `.asm` files and let `customasm` resolve
  labels, with duplicate-symbol checking. That is a driver script, not a backend feature.
- **A runtime.** crt0, `putchar`, `memcpy`, the memory map. Both routes need it; VCC
  merely starts you with more of it.

---

## 2. What the ArtISA backend has to absorb, whichever compiler you pick

These are the ISA facts from `FEASIBILITY.md` §2 as of `artvm 2.0.1`, expressed as
backend work. §2.1 records what `artvm 2.1.0` deleted from the table:

| ISA fact | Backend consequence |
| -------- | ------------------- |
| No flags, no compare | Compare lowering becomes the 9-instruction sequence (proven in `spike/cmp_test.asm`); branch-on-compare must fuse, or the compare must materialise 0/1 in a register |
| Two-address ALU | Instruction selection inserts a `mov` when destination ≠ left source, or reuses the destination as source |
| Single `LR` | `call.c`/`frame.c` push LR at entry, restore at exit; nested calls are then safe |
| 19-bit ALU immediate | Constant materialisation is a shift/or sequence (~20–30 instructions for 64 bits) |
| 12-bit memory offset | Large frames and big structs need a computed base register |
| `ldi #label` is 19-bit | Any symbol address used as an immediate caps the image at ~256 KiB |
| Tagged pointers | Treat as opaque 64-bit values; never do arithmetic that reaches bit 56 |
| `int` width | If the frontend fixes `int` at 32 bits, the backend must emulate 32-bit wrap and sign-extension with `shli 32; shrsi 32` (ArtISA has no 32-bit ops) |
| No FP register file | `fadd`/`fmul`/… operate on raw `f64` bits in GPRs; an FP register class in the backend maps to GPRs, or floats are deferred |
| No syscalls, no stdin | Runtime is crt0 + MMIO stdout; `main`'s return value only survives in a register (`r0`) for the dump |

This table is why the backend is not a mechanical transliteration: the ISA lacks
condition codes, a 32-bit mode, and a flat relocation model. The ISA-side changes
that would delete several rows from it are proposed in
[`ISA_PROPOSAL.md`](ISA_PROPOSAL.md); the backend can be written against today's
ISA and take advantage of them later.

### 2.1 What `artvm 2.1.0` deleted from that table

Those P0/P1 changes landed before any backend code was written, which retires most
of the upper half. Current facts, from `../artvm/MANUAL.md`:

| 2.0.1 row | 2.1.0 reality |
| --------- | ------------- |
| No flags, no compare | `cmp` (u64), `cmps` (i64) and `fcmp` (f64) write −1/0/+1, and `jez`/`jgz`/`jlz` test the result, so a C 0/1 boolean is `cmp; shrsi #63` and a branch is `cmp` + one jump. Note the names: it is `cmp`, not `cmpu`, and `fcmp` orders NaNs rather than answering 0 for them. |
| `ldi #label` caps the image at 256 KiB | `lpc rd, #(label - $)` is one instruction and one word, PC-relative, ±256 KiB *per reference* instead of an absolute image ceiling. No `la` macro exists, and none is needed. |
| 19-bit ALU immediate | `andi`/`ori`/`xori` take an immediate, so a mask or a constant chunk is one word and needs no scratch register — a full 64-bit constant is 7 words, not the 20–30 the table above estimates. |
| `int` at 32 bits costs two words per op | `sxtw`/`uxtw` exist as ruleset macros and are only needed where bits 32–63 are observed — see §4, which is the corrected version of this row. |

Still true, and still backend work: two-address ALU, single `LR`, 12-bit memory
offsets, tagged pointers, no syscalls, no fused compare-and-branch (so a compared
branch is two instructions, not one). The FP row above is now historical:
`artvm` 3 added the f-bank (f0–f31, f64 only), and the backend supports doubles
with C `float` aliased to `double` — see `QBE_README.md` §3.8.

---

## 3. Candidates

| Compiler | What you write | What you get | Backend size | 64-bit | Maturity (12-12-2026) | License | Verdict |
| -------- | -------------- | ------------ | ------------ | ------ | --------------------- | ------- | ------- |
| **QBE + cproc** | one QBE target (`artisa/`) + a ~15-line cproc target entry | C11 frontend (cproc), SSA IL, optimiser, register allocator, spiller | ~1.5–2.5k lines | yes (`l` type) | QBE 1.3 (01-06-2026), cproc active to 06-2026 | MIT / ISC | **best fit** |
| **VCC** | one `backend/artisa/` + a target descriptor + libc port | C11 + preprocessor + optimiser + bare-metal libc (printf, malloc) + large test suite | ~2–4k lines backend, plus libc | yes, and `int` width is a descriptor knob | **very young**: created 02-10-2026, 5 stars, one author, active | MIT | best if you want the libc |
| **PCC** | `arch/artisa/` (table-driven) | C99 frontend | ~4–8k lines | yes (amd64, aarch64 backends exist) | mature, active to 05-12-2026 | BSD-style (SPDX NOASSERTION) | heavier fallback |
| **lcc** | a `.md` machine description | C89 frontend | ~1–2k lines | no x86_64; 32-bit-centric | dead since 4.2 (2002) | non-commercial restriction | no |
| **TCC** | edit `tccgen.c` per arch — a fork | C99 frontend | ~2–3k lines of edits | has arm64/riscv64 targets | active | LGPL-2.1 | fork, not a strap-in; ELF-centric |
| **chibicc** | rewrite `codegen.c` | teaching C frontend, no optimiser | ~1.5k lines | rewrite for 64-bit | stable, minimal | MIT | learning only |
| **SDCC** | new port | C89 embedded frontend | large | no (8/16-bit) | active | GPL-2.0 | no |
| **libFirm + cparser** | new libFirm backend | C99 frontend + graph IR | large | yes | mostly dormant | GPL-2.0 | no |
| **GCC / LLVM** | target description / TableGen + ISel + MC | everything | huge | yes | mature | GPL / Apache | too large (already rejected in `../artvm/FUTURE.md` §8) |

The two that survive the filter with a reasonable effort are QBE+cproc and VCC. The
rest either lack 64-bit, are dead, or require forking the frontend rather than adding a
target.

---

## 4. QBE + cproc — the chosen route

**Why it fits.** QBE is the "small LLVM": ~10k lines of C, a documented SSA IL, and a
`Target` struct whose fields are exactly the machine-dependent decisions — register
sets, ABI hooks, instruction selection, emission. Its three existing targets are
`amd64` (two-address, like ArtISA), `arm64` and `rv64` (both flagless, like ArtISA).
The RISC-V target is 1,546 lines total: `abi.c` 653, `emit.c` 581, `isel.c` 255,
`targ.c` 57.

cproc is the C11 frontend. It emits QBE IL and needs only a target entry for a new ABI.
Its `targ.c` shows how small that is: name, `va_list` type, `wchar_t`, `signed char`.

### Integration points

New files, mirroring `rv64/`:

```
artisa/all.h     register enums, instruction enums
artisa/targ.c    Target: gpr0, ngpr, nfpr, rsave/rclob, retregs, argregs,
                 abi0/abi1, isel, emitfn, emitfin
artisa/isel.c    QBE ops -> ArtISA Ins; compare lowering; two-address fixups;
                 constant materialisation
artisa/emit.c    Ins -> customasm mnemonics and directives
artisa/abi.c     r10-r15 arguments, r0 return, r31 frame, LR spill, varargs
```

Plus: `extern Target T_artisa;` and an entry in `tlist[]` in `main.c`, the new dir in
the `Makefile`, and a cproc `targ.c` entry.

### Evidence the IL is the right level

QBE's bundled `minic` frontend compiled this:

```c
main() {
    int n; int s;
    s = 0; n = 1;
    while (n <= 10) { s = s + n; n = n + 1; }
    printf("%d\n", s);
}
```

to:

```
export function w $main() {
@l0
    %n =l alloc4 4
    %s =l alloc4 4
    storew 0, %s
    storew 1, %n
@l1
    %t5 =w loadw %n
    %t4 =w cslew %t5, 10
    jnz %t4, @l2, @l3
@l2
    %t9 =w loadw %s
    %t10 =w loadw %n
    %t8 =w add %t9, %t10
    storew %t8, %s
    ...
}
```

The mapping is direct: `alloc4` → frame slot, `storew`/`loadw` → `wmw`/`rmws`,
`jnz` → `jnz`, `add` → `add` plus a `mov` for two-address. `cslew` is the one op
that needs a real decision: QBE wants a 0/1 boolean and `cmps` writes −1/0/+1, so
`isel.c` either emits `cmps; shrsi #63` or keeps the three-way value and tests it at
the branch. Materialising only where QBE uses the value as an integer, and keeping
−1/0/+1 where it is immediately branched on, is the one early isel optimisation
worth making.

### The `int`-width question: settled in favour of C's 32 bits

cproc's `type.c` hardcodes `typeint = 4 bytes`, `typelong = 8 bytes`. QBE therefore
emits `w` (32-bit) operations for C `int`, and ArtISA has no 32-bit ALU. Two options:

- **Emulate `w` in `isel.c`**: `sxtw`/`uxtw` (ruleset macros, `ISA_PROPOSAL.md` §6)
  restore the sign-extended representation where it is observed.
- **Patch cproc** to make `int` 8 bytes (a one-line change in `type.c`, but a fork of
  a core assumption, and it changes integer promotion widths).

**Decided: emulate, with cproc unpatched** — `int` stays 4 bytes, following C
(`FEASIBILITY.md` §9.2). This survey originally priced that as "two extra
instructions per 32-bit op" and treated the two
routes as close to equally
unattractive. That was wrong, and the correction is why the first option wins:
`add`, `sub`, `and`, `or`, `xor` and the low half of `mul` already leave the low 32
bits correct mod 2³², with the stale bits kept above them, so a result that is never
looked at above bit 31 needs no extension at all. `sxtw`/`uxtw` are needed only where
bits 32–63 are observed: unsigned div/rem, a signed 32-bit compare, an arithmetic
32-bit shift, a branch on bit 31, the high half of a product, and a width-changing
conversion.

Two constraints follow from both being assembler macros rather than opcodes: the
operand is also the destination (`sxtw rd` only), so deriving into another register
costs a `mov` first; and neither can invent a scratch register, so anything that
needs one is an ISA question. Restricting v0 test programs to `long`/`long long`
remains the cheapest way to bring the backend up, and it is what §8 does.

---

## 5. VCC — the batteries-included alternative

**Why it fits.** VCC states the property you want as its design goal: *"One
machine-independent front end produces a simple intermediate code; a separate code
generator per target turns it into assembly. Adding a machine means writing one more
code generator."* It is C11, MIT, and already has bare-metal targets (riscv64/32,
aarch64, arm32, avr, msp430, mmix, besm6) with `crt0`, `libc.a` and linker scripts.
Its per-target descriptor in `semantic/target.c` is a table entry: type sizes,
alignment, `char` signedness, bit-field rules, endianness, `va_class`.

That descriptor is the strongest single argument for VCC: **`int` width is a knob**,
unlike cproc. Setting `int` to 8 bytes avoids the entire 32-bit emulation problem.

### Integration points

```
backend/artisa/          main.c, codegen.c, instr.c, emit.c, frame.c,
                         call.c, data.c, regalloc.c, peephole.c, internal.h
semantic/target.c        "artisa" descriptor entry
backend/CMakeLists.txt   add_subdirectory(artisa) + genartisa target
cc/ + lower/             target registration and driver plumbing
libc/artisa/             crt0.S, freestanding headers, minimal libc
```

The RISC-V backend is the template (12 files, ~170 KB of C). You can turn off the
optimiser passes while bringing it up: the docs mention `--no-regalloc`,
`--no-peephole`, `--frame-pointer`.

### The caveats

- **Age.** Created 02-10-2026, 5 stars, one author, last push 09-12-2026. It is
  active and coherent, but two months old means the interfaces you build against can
  move. QBE has been stable for a decade.
- **Size.** The RISC-V backend is ~5k lines, and its libc is real (printf, malloc,
  setjmp). Even with passes disabled, it is more code to understand than a QBE target.
- **Linker model.** VCC's driver expects binutils-style assemble + link. You replace
  that with concatenate + `customasm`, same as the QBE route.

---

## 6. PCC — if maturity matters more than effort

PCC is a real portable C compiler with `arch/amd64`, `arch/arm`, `arch/aarch64` and
more, active in December 2026, 118 stars. Adding `arch/artisa/` means writing
`code.c`, `local.c`, `local2.c`, `order.c`, `table.c`, `macdefs.h` — the amd64 set is
about 123 KB, so ~4k lines. It is C99, not C11, the code is old C, and the build is
autoconf-based. There is no bare-metal runtime to inherit. Choose this only if "the
compiler has existed for 20 years" outweighs "the backend is twice the size of QBE's".

---

## 7. Recommendation — and the decision

**Chosen: QBE + cproc** (settled 12-12-2026). **VCC** stays the fallback if it turns
out the C library is the part worth inheriting, and the `riscv64` backend remains the
worked example to read when the QBE IL does something unexpected.

For the record, the comparison that settled it:

- The backend you actually write is smallest with QBE, and QBE was explicitly prepared
  for new targets (its git history has a "prepare for multi-target" change; `rv64`
  and `amd64` already demonstrate the two hard shapes: flagless and two-address).
- QBE's `Target` interface is a small, readable contract; VCC's backend is a
  directory of interacting passes.
- Maturity: QBE 1.3 is a decade-old design with a 2026 release; VCC is two months old.
  For a project you will live in, that difference matters more than VCC's libc.
- The `int`-width caveat is real but contained: emulate `w`, or keep v0 programs on
  `long`, and revisit if it hurts.

What this recommendation does **not** buy: a runtime. You still write `crt0`, the
memory map, `putchar`/`puts`/`memcpy`, and the "linker" concatenation script. Those are
the same tasks as the from-scratch route in `FEASIBILITY.md`; the compiler choice only
removes the frontend and the optimiser.

---

## 8. The next spike (ready, not started)

Time-boxed, end-to-end, and it validates the whole chain before committing.
**Blocked as of 12-12-2026: neither QBE 1.3 nor cproc is on this machine**, so step 1
begins by fetching them; nothing under `~`, `/opt` or `/usr/local/src` matches.

1. Build QBE 1.3 and cproc; confirm `cproc -emit-qbe` produces IL for a `return 42;`
   program. (Earlier in this survey QBE built cleanly here and `minic` ran; that tree
   is gone.)
2. Add a minimal `artisa` QBE target that handles only `alloc`, `store`, `load`,
   `add`, `sub`, `copy`, `jmp`, `jnz`, `ret`, `call`. No optimiser, no floats, no
   varargs.
3. Emit `.asm` text for a `main` that returns a constant, assemble with `artvm asm`,
   and read the value out of the dump.
4. Only if that works: add the compare lowering (`cmp`/`cmps` + `shrsi #63` for a
   0/1, or the three-way value kept for a branch), two-address fixups, the ABI, and
   `crt0`/`putchar`.

If step 1 or 2 exposes a mismatch that the survey missed, the fallback is VCC's
`riscv64` backend as a worked example of the same ISA shape.

---

## 9. Sources read

| Claim | Source | Date |
| ----- | ------ | ---- |
| QBE 1.3 release, target list, `-t` | `c9x.me/compile/releases.html`, source tarball, local build | 01-06-2026 release; read 12-12-2026 |
| QBE pinned revision | `qbe/` at tag `v1.3` (`c081897`), built and run here | 12-12-2026 |
| QBE `Target` struct and `rv64` line counts | `qbe/all.h:47-54`, `qbe/rv64/*` at `v1.3` | 12-12-2026 |
| cproc C11, ISC, active | `git.sr.ht/~mcf/cproc` — the surveyed host was listed as codeberg, but the checkout's origin and the authoritative history are sourcehut | commits to 01-06-2026, read 12-12-2026 |
| cproc pinned revision | `cproc/` at `d1c53dd`, no tags published | 12-12-2026 |
| cproc `int` = 4 bytes | `cproc/type.c:29` | 12-12-2026 |
| cproc targets are small entries | `cproc/targ.c`, `struct target` in `cc.h:355` | 12-12-2026 |
| VCC design goal, targets, MIT | `github.com/sergev/vcc` README | 12-12-2026 |
| VCC age/activity | GitHub API: created 02-10-2026, pushed 09-12-2026, 5 stars | 12-12-2026 |
| VCC target descriptor | `semantic/target.c` | 12-12-2026 |
| PCC backends, activity | `github.com/PortableCC/pcc`, `arch/amd64` listing | pushed 05-12-2026 |
| lcc 4.2, 2002, 32-bit targets | `github.com/drh/lcc`, Wikipedia, `interface4.pdf` | 12-12-2026 |
