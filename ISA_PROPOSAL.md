# ArtISA v2.1 — ISA changes for a C compiler backend

Status: **P0 and P1 implemented** in `artvm 2.1.0` and recorded there as A1–A3 in
`../artvm/FUTURE.md`; the VM-side items in §8 are not implemented. Later,
`artvm 3.0.0` added the f-bank (`f0`–`f31`, `f64` only), which the C toolchain
now uses; see `../artvm/MANUAL.md` §6.6 and `QBE_README.md` §3.8. Written
12-12-2026 against `artvm 2.0.1` and kept as the record of *why* these
instructions look the way they do — four details changed on the way in, so read
§0 before trusting any encoding below.

Scope: only changes that remove work a **compiler backend** would otherwise do.
No instruction below is required by hand-written assembly; each one is ranked by
how many instructions it deletes from generated code.

Ground rules from `../artvm/AGENTS.md` still apply: the encoding, semantics and
trap behaviour had to be agreed here before any code was generated from it.
`src/instruction.rs` and `src/cpu.rs` are ground truth now; where this document
disagrees with them, they win.

---

## 0. Status: what actually landed

Four details differ from what this document proposed. These are the ones a backend
written from the sections below would get wrong, so they come first.

| Proposed | Landed | Consequence for a backend |
| -------- | ------ | ------------------------- |
| `cmpu` (unsigned) + `cmps` (signed) | `cmp` (unsigned) + `cmps` (signed) + `fcmp`, at `0x69`–`0x6B` | Emit `cmp` for unsigned; **there is no `cmpu`**. `fcmp` was added and orders by `total_cmp`, not IEEE: a NaN sorts *above* `+inf`, so NaN-correct C float compares must use `flt`/`fle`/`feq` (which answer 0/1), not `fcmp` + branch. |
| `lpc rd, #imm19` on the free `0x50` | `0xF2`, by spending `lpc`'s previously unused 19 bits; `lpc rd` is a ruleset alias for an immediate of 0 | No new opcode was spent, and `0x50` is still free. |
| an optional `la` assembler macro | not added — and not needed | `lpc rd, #(table - $)` assembles as written and resolves to the label address (checked against `artvm asm`). Emit that literal. |
| `sxtw`/`uxtw` as opcodes `0xF4`/`0xF5` | ruleset macros, two words each, no opcode; `0xF4`/`0xF5` stay free | Same-register only, and not needed after every 32-bit op — see §6, which is the part a backend most needs to read. |

`andi`/`ori`/`xori` landed at `0x09`–`0x0B` as proposed, with the sign-extension
behaviour the sketch in §5 describes.

---

## 1. What the backend needed, and what the ISA cost

From `FEASIBILITY.md` and `BACKENDS.md`, a C backend emits these shapes constantly:

| Backend need | Current ArtISA cost | Proposal |
| ------------ | ------------------- | -------- |
| Ordering compare (`<`, `<=`, `>`, `>=`) | 9-instruction sign-boundary sequence, or a helper call | **`cmps` / `cmp`** |
| Address of a label or constant | `ldi #label`, absolute and capped at 256 KiB; `lpc` + `addi` with a bias | **`lpc rd, #imm19`** |
| Build a 64-bit constant | `ldi` + `shli` + `or` with a scratch register | **`andi` / `ori` / `xori`** |
| Wrap a value to 32 bits | `shli #32` + `shrsi #32` (2 instructions per `int` op) | **`sxtw` / `uxtw`** (conditional) |
| Compare then branch | `cmp` + `jez/jgz/jlz` = 2 instructions | fused branches (deferred) |

The first three are the ones worth doing now. The 9→2 reduction in comparison
code is the single largest win in the whole project.

---

## 2. Summary

| Mnemonic | Opcode | Form | Replaces | Priority |
| -------- | -----: | ---- | -------- | -------- |
| `cmps rd, rs1, rs2` | `0x6A` | R1R2R3 | 9-instruction signed compare | **P0** |
| `cmp rd, rs1, rs2` | `0x69` | R1R2R3 | 9-instruction unsigned compare | **P0** |
| `lpc rd, #imm19` | `0xF2` | R1Imm19 | `ldi #label`, `lpc` + `addi` | **P0** |
| `andi rd, #imm19` | `0x09` | R1Imm19 | mask via a constant register | **P0** |
| `ori rd, #imm19` | `0x0A` | R1Imm19 | `ldi` + `shli` + `or` scratch | **P0** |
| `xori rd, #imm19` | `0x0B` | R1Imm19 | `not` + constant register | **P0** |
| `sxtw rd` | *(macro)* | R1 | `shli #32; shrsi #32` | **P1 done as a macro** |
| `uxtw rd` | *(macro)* | R1 | `shli #32; shri #32` | **P1 done as a macro** |
| `beq/bne/blt/bge/bltu/bgeu` | `0x26`–`0x2B` | R1R2Imm14 | `cmp*` + branch (2 → 1) | P2, defer |

All these opcodes were unassigned when this was written, so nothing was
renumbered and no existing image changed meaning. The landed set is confirmed by
the opcode map in `../artvm/MANUAL.md` §6.10.

---

## 3. P0 — `cmps` / `cmp` (integer compare)

### What it does

```
cmps rd, rs1, rs2      ; rd = -1 if rs1 < rs2  (signed i64)
                       ; rd =  0 if rs1 == rs2
                       ; rd =  1 if rs1 > rs2
cmp  rd, rs1, rs2      ; the same, reading both as u64
```

`rd` is written; `rs1` and `rs2` are read and left alone. The result is a full
64-bit value: all-ones, zero, or one. It is deliberately **not** a flags
register and carries no hidden state.

Branch mapping, using the existing conditional jumps:

| C condition | Sequence |
| ----------- | -------- |
| `a == b` | `cmps rd, a, b; jez rd, target` |
| `a != b` | `cmps rd, a, b; jnz rd, target` |
| `a < b`  | `cmps rd, a, b; jlz rd, target` |
| `a > b`  | `cmps rd, a, b; jgz rd, target` |
| `a <= b` | `cmps rd, a, b; jgz rd, else` |
| `a >= b` | `cmps rd, a, b; jlz rd, else` |

For unsigned operands, use `cmp` in place of `cmps`; the branch instructions
and the result convention are unchanged. The comparison itself is done by the
VM with `i64::cmp`/`u64::cmp`, so it is exact at the sign boundary by
construction.

Materialising a C `0/1` boolean:

```
cmps  rd, a, b
shri  rd, #63        ; 1 when the result was -1 (a < b), else 0
```

`a > b` is the same with the operands swapped: `cmps rd, b, a; shri rd, #63`.
`a <= b` swaps and inverts: `cmps rd, b, a; shri rd, #63; xori rd, #1`.
`a >= b` keeps the operands and inverts: `cmps rd, a, b; shri rd, #63; xori rd, #1`.
That is why `xori` is in P0.

### Design choice: three-way result, not `slt`/`sltu`

The RISC-V alternative is `slt rd, rs1, rs2` / `sltu`, which writes 1 when
`rs1 < rs2` and 0 otherwise. That makes `a < b` a direct value, but `a <= b`
and `a >= b` need a swap plus `xori #1` or an extra branch, and equality is a
separate `xor` + `jez`.

The three-way result costs one `shri #63` when a C `0/1` value is wanted, and
buys all six branch conditions from the existing `jez`/`jgz`/`jlz` with no
swaps. Since a compiler branches far more often than it materialises a boolean,
the three-way form is the better fit for this ISA. It won: `FUTURE.md` A2
records it as the mask form, with `−1` doubling as an all-ones condition.

### Why it is the biggest win

The workaround this replaced was nine instructions per ordering compare, or a
helper call of nine plus the call overhead. `cmps` is one instruction, so a loop
condition drops from ten instructions (`9 + jlz`) to two (`cmps` + `jlz`).
Every ordering comparison in `spike/compiler_output.asm` cost nine instructions;
that sequence was the largest single code-size cost in the feasibility spike,
and this removes it entirely.

It also removes a correctness trap: the sequence is only correct if the backend
remembers the sign-boundary case analysis. The VM doing `i64::cmp`/`u64::cmp`
cannot get it wrong.

### Encoding

```
31      24 23   19 18   14 13    9 8       0
+---------+-------+-------+-------+---------+
| 0x69/6A |  rd   |  rs1  |  rs2  | 0...0:9 |
+---------+-------+-------+-------+---------+
```

This reuses the existing `mul`/`div`/`feq` shape (`R1R2R3`), so no new decoder
helper is needed. Aliasing is well-defined: read both sources before writing
`rd`, so `cmps r5, r5, r6` and `cmps r5, r6, r5` both mean what they read as.
`cmps r5, r5, r5` writes 0.

### What landed

As sketched: `cmp`/`cmps` are `R1R2R3` arms in `src/cpu.rs` that hoist both sources
into locals before writing `rd`, so aliasing is safe. The opcode split is the
reverse of the sketch this section used to carry — `0x69` is the **unsigned** `cmp`
and `0x6A` the signed `cmps` — and `fcmp` took `0x6B`. `MANUAL.md` §6.7 has the
current text.

No trap. Every 64-bit pattern is a valid operand.

---

## 4. P0 — `lpc rd, #imm19` (PC-relative address)

### What it does

```
lpc rd, #imm19     ; rd = PC + sign_extend(imm19)
```

`PC` is the address of the `lpc` itself, the same base the relative jumps and the
existing no-immediate `lpc rd` use. The immediate is a signed **byte** offset,
range ±262,143. The result is an ordinary 64-bit address.

Assembler:

```asm
    lpc r1, #(table - $)      ; r1 = address of table
    lpc r2, #-8               ; r2 = PC - 8
```

A macro would make the common case shorter, but it turned out not to be needed:
customasm resolves the expression in the immediate slot directly, so
`lpc r1, #(table - $)` assembles as written (verified against `artvm asm`).

### Why it matters

Two problems, one instruction:

1. **The 256 KiB ceiling.** `ldi rd, #label` is an absolute 19-bit offset, so any
   image that uses addresses as literals must stay below 256 KiB. A PC-relative
   form is bounded only by the distance from the instruction to the data, so code
   and data can be interleaved and the image can grow past 256 KiB as long as no
   single reference exceeds ±256 KiB.
2. **The bias.** Without it, the compiler emits `lpc rd; addi rd, #(label - $)`
   and has to remember that `lpc` yields its own address while `addi` runs one
   word later. Every backend gets that wrong once. `lpc rd, #(label - $)` is
   exact by construction.

It also makes the output position-independent within the ±256 KiB window, which
is useful when a driver concatenates translation units in a different order.

### Encoding

```
31      24 23   19 18                          0
+---------+-------+-----------------------------+
|  0xF2   |  rd   |        imm19 (signed)       |
+---------+-------+-----------------------------+
```

This was proposed as the free `0x50` slot (old `lda`). It landed at **`0xF2`**
instead, by spending the 19 bits `lpc` was already holding as padding, so `0x50`
stayed free. The shape is the existing `R1Imm19` that `ldi`/`addi`/`shli` use. No
new decoder.

### What landed

The opposite of the paragraph this section originally ended with: `lpc` widened
in place at `0xF2` from `R1` to `R1Imm19`, and `lpc rd` is now a ruleset alias for
an immediate of 0, so old images keep their meaning without a second opcode.
`MANUAL.md` §6.8 has the current text.

---

## 5. P0 — `andi` / `ori` / `xori` (immediate bitwise)

### What they do

```
andi rd, #imm19     ; rd = rd & sign_extend(imm19)
ori  rd, #imm19     ; rd = rd | sign_extend(imm19)
xori rd, #imm19     ; rd = rd ^ sign_extend(imm19)
```

The immediate is sign-extended to 64 bits exactly as `ldi`/`addi` are, so
`andi rd, #-1` is a no-op, `ori rd, #-1` sets every bit, and `xori rd, #-1` is
`not rd`.

### Why the compiler needs them

- **`ori` is how a 64-bit constant is built without a scratch register.**
  Today: `ldi rd, #hi; shli rd, #k; ldi rt, #lo; or rd, rt`. With `ori`:
  `ldi rd, #hi; shli rd, #k; ori rd, #lo`, one instruction shorter and no
  scratch register. A 64-bit constant becomes a chain of `shli`/`ori` pairs.
- **`andi` is how a variable shift is made safe.** `shl rd, rs` traps when the
  count is above 63. `andi rs, #63` before the shift turns C's undefined
  behaviour into a defined result for one instruction. It is also the mask for
  byte/half extraction and for 32-bit emulation where `sxtw` is not used.
- **`xori` is the invert-and-test idiom**, and it complements `not` when the
  mask is an immediate: `xori rd, #1` flips one bit; `xori rd, #-1` is a full
  invert with no second register.

### Encoding and implementation

Landed as written. Same `R1Imm19` shape as §4, three new opcodes in the
immediate-ALU group:

```
0x09 andi    0x0A ori    0x0B xori
```

- `src/instruction.rs`: enum `andi(R1Imm19)`, `ori(...)`, `xori(...)`;
  `decode` arms; `Inst::from` → `Inst::i(op, rd, imm)`.
- `src/cpu.rs`: one arm each, e.g.
  `self.registers[inst.rd()] &= inst.imm() as u64;` (the `i32 as u64` cast is the
  sign extension). Same for `|=` and `^=`.
- ruleset: three rules mirroring `ldi`, with `(imm & 0x7FFFF)`.
- `MANUAL.md` §6.1 and the opcode map.

No trap. Note the usual `i19` aliasing: `#0x40000` is −262,144, and only above
`0x7FFFF` is a literal an assembly error. Document it the same way `ldi` does.

---

## 6. P1 — `sxtw` / `uxtw`, landed as ruleset macros

### What they do

```
sxtw rd     ; rd = (rd as u32 as i32) as i64 as u64   (sign-extend low 32)
uxtw rd     ; rd = (rd as u32) as u64                  (zero-extend low 32)
```

Encoding: none. They landed as two-word ruleset macros, not opcodes:
`shli rd, #32` then `shrsi rd, #32` (or `shri`), so `0xF4`/`0xF5` stayed free and
the instruction shape is `op | rd | 0^19` only if they are ever promoted.

### Why they are needed (the width question is settled)

`int` is 32 bits (`FEASIBILITY.md` §9.2), so the low 32 bits must be wrapped and
sign-extended at the sites that observe them — fewer sites than it sounds, see the
cost note below. `sxtw`/`uxtw` name that shift pair in one line, which is enough to
implement QBE's `w` class on a 64-bit-only ALU:

```
add   rd, rs      ; 64-bit add
sxtw  rd          ; truncate to 32 and sign-extend
```

For unsigned `int`, `uxtw` after the op. Multiplication needs only `sxtw` (the
low 32 bits of the 64-bit product are the 32-bit product). Comparisons compare
the sign-extended values.

### The cost is smaller than it looks — read this before budgeting for it

The ruleset's own comment is the operative advice: these are for the sites where
the upper 32 bits are actually *observed*, and deliberately not something to put
after every 32-bit operation. `add`, `sub`, `and`, `or`, `xor` and the low half of
`mul` already leave the low 32 bits correct mod 2³², with the garbage kept above
them, so the wrap is free for anything that does not look upward. The sites that
do observe bits 32–63 are: an unsigned division or remainder, a signed 32-bit
compare, an arithmetic (sign-propagating) 32-bit shift, a branch on bit 31, the
high half of a product, and a width-changing conversion.

Two shape constraints follow from it being a macro: it rewrites **the same**
register (`sxtw rd` only), so a derived value costs a `mov rd, rs` first; and it
cannot invent a scratch register, so anything needing one — a masked 32-bit shift
count, a 32-bit `mul` whose discarded high half must not land in a live operand —
is not expressible as a macro and would be an ISA question.

### What landed

```asm
#ruledef {
    sxtw {rd: reg} => asm {
        shli {rd}, #32
        shrsi {rd}, #32
    }
    uxtw {rd: reg} => asm {
        shli {rd}, #32
        shri {rd}, #32
    }
}
```

Two words, two cycles, no decoder involvement — a dump or single-step trace shows
the shifts, so a backend cannot expect to see them by name. Verified on the real
VM: `uxtw` of `-1` gives `0x0000_0000_ffff_ffff`, `sxtw` of `-5` is unchanged.

---

## 7. P2 — fused compare-and-branch (defer)

The natural next step after `cmp` is to fuse the compare and the branch:

```
beq  rs1, rs2, target      0x26
bne  rs1, rs2, target      0x27
blt  rs1, rs2, target      0x28
bge  rs1, rs2, target      0x29
bltu rs1, rs2, target      0x2A
bgeu rs1, rs2, target      0x2B
```

Encoding: `op | rs1 | rs2 | imm14`, where `imm14` is a signed **word** offset
(±8,191 words ≈ ±32 KiB). This saves one instruction per compare-and-branch and
avoids clobbering a scratch register. It costs six opcodes, a new decode helper
(`decode_r1r2_imm14`), a new `Inst` packing shape, and a branch reach four times
smaller than the existing conditional jumps.

**Recommendation: do not add this yet.** `cmp` + `jez/jgz/jlz` is already two
instructions, and the 9→2 win is the one that matters. Fused branches are a
peephole-level optimisation; add them only if a real compiler's profile shows
compare/branch pairs dominating. If they are added, the offset should be
`imm14` words and the assembler should `$assert` the ±8,191 range.

---

## 8. VM-side changes (not instructions)

**Not implemented as of `artvm 2.1.0`** — both items below are still open in
`FUTURE.md`. They do not change the ISA but remove the two worst debugging
obstacles for a compiler that emits thousands of instructions nobody wrote by hand.

### 8.1 Traps should carry `PC` and the offending word

Today `Trap` has no `pc` and no word, so a compiler bug that produces
`IllegalInstruction` or `MisalignedAccess` gives only the final register dump.
Proposal: keep `Trap` as the kind, and add the context at the execution
boundary:

```rust
struct Fault {
    trap: Trap,
    pc: u64,          // address of the instruction that trapped
    word: Option<u32> // the fetched word, when the fetch succeeded
}
```

`Cpu` already knows `self.pc` in `step`; the loop can wrap the error on the way
out. Print it in the `VM Error ->` line and in the dump header. This is the
single highest-value VM change for compiler work, and `FUTURE.md` §11 already
lists it as an open item.

### 8.2 `run` should report the retired instruction count

`run()` returns `Ok(())` and `Cpu::cycles` is private, so a compiler test harness
can only scrape the dump. Returning the count (or making `Cpu::cycles()` public)
lets the compiler's test suite assert "this program takes N cycles" and compare
codegen variants. `FUTURE.md` §5.1 lists this as the smallest open item.

---

## 9. What not to add

| Tempting addition | Why not |
| ----------------- | ------- |
| **Flags / status register** | It contradicts the ISA's "every instruction names its destination, nothing is implicit" property. It would complicate the `Inst` packing, the icache and every arithmetic arm. `cmp` gives the same power with an explicit destination and no hidden state. |
| **32-bit ALU / 32-bit mode** | It doubles the ISA. Define C `int` as 64-bit, or use `sxtw`/`uxtw` + `andi` when standard `int` is required. |
| **64-bit immediate instruction** | Impossible in a 32-bit word. `lpc` + a `#d64` literal pool read with `rmd` is the two-instruction answer and is already expressible. |
| **Dedicated `push`/`pop`** | `wlr [r31, #-8]!` and `rlr [r31], #8` are already one instruction each. |
| **Dedicated `call`/`ret`** | `jlw`/`jlr` and `rtl` already are that pair. |
| **Wider memory offsets** | The 12-bit window is enough for typical frames; a larger frame gets one `addi` into a scratch. Widening it would cost the `pre`/`wb` bits. |
| **`cmov`** | Useful later for branchless code, not needed for a correct backend. |
| **Three-register ALU (`add rd, rs1, rs2`)** | The two-address form plus a `mov` is the existing design; the compiler's register allocator is expected to coalesce the copies. A parallel eight-opcode family for one saved `mov` is not worth the surface yet. |
| **Unaligned load/store** | The VM traps on misalignment by design, and `memcpy`/packed access lowers to byte accesses. Adding unaligned widths would weaken the one rule that catches layout bugs. |
| **`clz`/`ctz`/`popcount`/`bswap`** | Not needed by a minimal C backend; they can be library routines. |
| **`hlt #status`** | The host cannot see a status anyway. The dump shows every register, so `main`'s return value in `r0` is enough for tests. |

---

## 10. Compatibility and versioning

- All proposed opcodes were unassigned when the work started. Existing images
  kept their meaning; no instruction was renumbered or retired, and the two
  additions that could have spent a new opcode (`lpc`'s immediate, the
  `sxtw`/`uxtw` macros) did not.
- New images that use the new opcodes need `artvm 2.1.0` or later. The `.artim`
  container `VERSION` is a format version, not an ISA version, so it did not
  change. The additions are in `MANUAL.md` and marked done as A1/A2/A3 in
  `FUTURE.md`.
- The project already treats a stale or unknown opcode as `IllegalInstruction`
  rather than as a no-op, which is the right failure mode for this.

---

## 11. Implementation order and test plan

Landed in the order recommended below — `cmp`/`cmps` first, then `lpc` and the
bitwise immediates together. Two plan details did not survive contact:

- The `fcmp` that landed was not proposed here, and the unsigned compare is `cmp`,
  not `cmpu` (§0).
- The tests went into `asm/examples/validation.asm`, not a new `isa_ext.asm`, so
  the suite is now thirteen tests. The worry that this would force a change to the
  `r30` pass marker was unfounded: `0x7FFF` is a sentinel that no test number can
  collide with, not a count of tests, so it stayed.

Each item landed as one reviewable unit: `instruction.rs` + ruleset + `cpu.rs` +
docs + a test, in that order.

1. **`cmps`/`cmp`.** Test the sign boundary (`i64::MIN` vs `1`, `1` vs
   `i64::MIN`, `-5` vs `-1`), the unsigned boundary (`0` vs
   `0x8000_0000_0000_0001` and back), equality, and aliasing
   (`rd == rs1`, `rd == rs2`, all three equal). The cases already exist in
   `spike/cmp_test.asm` and were ported into `validation.asm`.
2. **`andi`/`ori`/`xori`.** Test `#-1` (no-op / all-ones / invert), a positive
   mask, and a negative immediate (`#-262144`). Test a 64-bit constant built
   with `ldi` + `shli` + `ori` and compare against `#d64`.
3. **`lpc rd, #imm19`.** Test a forward label, a backward label, `#0` (must
   equal the old `lpc rd`), and an offset near the ±262,143 edge in an
   arithmetic check. There is no `la` macro to test (§0) — `lpc rd, #(label - $)`
   is the spelling, and it needs no macro.
4. **`sxtw`/`uxtw`** — landed as macros, so the test is the macro expansion, not a
   decoder arm. `0xFFFF_FFFF` → `-1`, `0x8000_0000` → sign/zero extension.
5. **Fused branches** only if step 1's profile justifies it. Test signed and
   unsigned boundaries and the ±8,191-word range.

The separate example file turned out to be unnecessary — see the note at the top of
this section.

Cycle check after step 1: a loop condition that was ten instructions (`9 + jlz`)
is now two (`cmps` + `jlz`). That is measurable with the existing `Cycles`
column.

---

## 12. Recommendation

Implemented in the recommended order: **`cmps`/`cmp` → `lpc rd, #imm19` →
`andi`/`ori`/`xori` → `sxtw`/`uxtw` as macros.** Fused branches (§7) are still
deferred, and the VM-side items in §8 — trap context and the retired-instruction
count — are still open; neither blocks a backend from starting.

The set is deliberately small: six new opcodes that delete eight to ten
instructions per comparison and one or two per constant or mask, no new
architectural state, and no renumbering.
