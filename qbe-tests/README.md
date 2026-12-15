# qbe-tests — the artisa ladder

Every `*.ssa` here defines `f` and is compiled twice: for the host
(`-t amd64_sysv`, linked against `hostmain.c`) and for ArtISA (run on `artvm`).
The two results are compared, so the host backend is the reference and the
expected values are never hand-written.

```sh
./dt.py              # all 30, prints host vs artisa
./dt.py t_div.ssa    # one
./build.sh r1        # one, with the full state dump
```

`QBE` and `ARTVM` override the default paths (`../qbe/qbe` and
`../../artvm/target/release/artvm`).

| Test | Rung | Covers |
| ---- | ---- | ------ |
| `r1` | 1 | prologue/epilogue, `ret 42` |
| `r2` | 2 | add, sub, copy |
| `r3` | 3 | alloc, store, load |
| `r4` | 4 | parameters, call, call result |
| `r5` | 5 | `cslew` + `jnz`, a counting loop (55) |
| `t_int` | | `w` arithmetic wraps at 32 bits |
| `t_long` | | 64-bit arithmetic |
| `t_const` `t_kons` | | constant materialisation, 19/32/64-bit, chunk boundaries |
| `t_shifts` | | `shl`/`shr`/`sar`, counts ≥ width, `w` logical shift |
| `t_div` `t_wdiv` | | signed/unsigned div and rem, `w` and `l` |
| `t_cmp` `t_cmp64` `t_wcmp` | | all six relations, signed and unsigned, `w` and `l` |
| `t_mem` | | byte/half/word/long load and store |
| `t_alias` | | destination aliasing a dying second operand |
| `t_spill` `t_big` | | spilling, callee-saves, frame offsets past 2 KiB |
| `t_loop` | | a loop under heavy register pressure |
| `t_recur` `t_nested` `t_six` | | recursion, nested calls, six arguments |
| `t_ptr` `t_ptr2` | | symbol address, indirect call (`jlr`) |
| `t_data` | | a `data` block reached through its address; a dotted symbol name, which the emitter has to mangle for customasm |
| `t_far` | | a datum 300 KiB into the image — past every immediate range, so absolute addressing |
| `t_boolssa` | | comparison results *used as values* (a weighted sum of eleven of them) — the case where a truthy `-1` or `-2` shows up instead of `1` |
| `t_float` | | `f64` arithmetic, IEEE comparisons (including NaN), `cod`/`cuod`, int↔double conversions, unary negation, and a `d` datum in ROM |
| `t_floatcall` | | double arguments/returns mixed with integers, a double phi, callee-saved float register, frame slot, store/load and unary negation |

`stub.asm` is the stand-in for crt0: it calls `f` and halts. `build.sh` and
`dt.py` strip the compiler's `#include` before prepending their own, because
customasm rejects a second bank definition — the real pipeline needs a linker
step that does the same (README.md, `alink.sh`).
