# artisa-c

A C toolchain for ArtISA, the VM in `../artvm/`.

`cproc` (the C frontend) and `qbe` (the code generator) live here as
submodules, both on their `artisa` branch. Everything else in this directory is
the glue: the runtime the compiled code calls, the step that turns the
generator's output into a bootable image, the tests, and the design notes.

The compiler is a host program that emits ArtISA assembly as text. ArtISA has no
object format and no linker; an image is one block of code, assembled by the
VM's own assembler.

## Layout

| Path | What |
| ---- | ---- |
| `cproc/` | submodule — C frontend (`cproc-qbe`), emits QBE IL |
| `qbe/` | submodule — code generator with an `artisa` backend, emits ArtISA asm |
| `runtime/crt0.asm` | entry point: first word of the image, sets `r29` data base and `r30` stdout |
| `runtime/libc-min.asm` | `putchar`, `puts`, `print_int`, `malloc`, `free` |
| `alink.sh` | the "link" step: crt0 + compiled `.ql` + libc-min, one `#include`, duplicate-label check, `-r` to run |
| `cproc-tests/` | end-to-end C programs, `build.sh NAME` |
| `qbe-tests/` | QBE-level tests, differential against the host's amd64 backend |
| `spike/` | early hand-written assembly sketches, kept as references |
| `CPROC_README.md` | reference: every ArtISA patch to cproc, and why — what a rebase needs |
| `QBE_README.md` | reference: the whole `artisa` backend, its decisions, and the designs it rejected |
| `FUTURE.md` | living document: what works, what does not, what is next |
| `FEASIBILITY.md` | memory map, calling convention, the runtime plan |
| `BACKENDS.md` | why cproc + QBE rather than anything else |
| `ISA_PROPOSAL.md` | the ISA changes this toolchain needed |

`FUTURE.md` is the one to read first; it says what works, what does not, and
what is next.

## Build

```sh
git submodule update --init --recursive
make
```

That builds `qbe/qbe`, then configures `cproc` for `artisa-unknown-elf` and
builds `cproc/cproc`. By hand, the same thing:

```sh
make -C qbe
cd cproc && ./configure --target=artisa-unknown-elf \
	--with-qbe=/absolute/path/to/artisa-c/qbe/qbe && make
```

Two things are worth knowing. The driver is `cproc/cproc` — the target is
compiled in by `configure`, not chosen by the program's name. And `--with-qbe`
is required, because a stock QBE has no `artisa` target.

`configure` writes `cproc/config.h` and `cproc/config.mk`, which are gitignored
inside that submodule, so configuring for another target leaves the submodule
clean.

## Use

```sh
./cproc/cproc -S -o prog.ql prog.c     # cpp | cproc-qbe -t artisa | qbe -t artisa
./alink.sh -o prog.asm prog.ql         # crt0 + prog + libc-min
../artvm/target/release/artvm asm prog.asm --run

./alink.sh -r prog.ql                  # both steps, program output only
```

`cproc-tests/build.sh NAME` does the compile and the run in one go.

## Test

```sh
make check
```

What `make check` runs, in rising order of integration:

| Command | Covers |
| ------- | ------ |
| `cd qbe-tests && ./dt.py` | 30 QBE programs, ArtISA against the host |
| `cd cproc && ./runtests` | 196 frontend tests (target-independent; forces `-t x86_64-sysv`) |
| `./cproc-tests/build.sh count` | cproc → QBE → crt0 → libc-min → VM, expecting `55` |
| `./cproc-tests/build.sh hello` | the same, with a string literal, expecting `hello, ROM` |
| `./cproc-tests/build.sh globals` | mutable globals in RAM: initialised, zeroed and `static` |
| `./cproc-tests/build.sh ptrs` | pointers with static initialisers, into ROM and RAM |
| `./cproc-tests/build.sh demo` | a sieve, recursion, a `switch`, a ROM string, globals |
| `./cproc-tests/build.sh float` | `double` and aliased `float`: arithmetic, comparisons, conversions, globals, NaN and `-0.0` |
| `./cproc-tests/build.sh malloc` | allocator: alignment, reuse, coalescing, `malloc(0)`/`free(0)` |

`ARTVM` overrides the VM path, `QBE` and `CPROC` override the binaries.

## Status

Works today: `int`, `char`, `long`, `float`/`double`, pointers, arrays,
functions up to six arguments, recursion, loops, branches, string literals and
`const` data in ROM, mutable globals in RAM (initialised, zero-initialised and
`static`), pointers with static initialisers, `putchar`, `puts`, `print_int`,
`malloc` and `free`.
ArtISA's float bank is f64 only, so C `float` is an alias of `double` (both are
8 bytes and every operation is a QBE `d`). ROM addresses are absolute and reach
all 64 MiB, so a large image is a density question, not a limit.

Does not, each failing with a message rather than miscompiling: more than
256 KiB of writable data (`#assert` in the emitted assembly), single-precision
(`Ks`) operations in hand-written QBE IL (C has no separate `float` type),
structs or unions by value, varargs, `alloca` and VLAs, more than six
arguments, and multiple translation units — QBE numbers its local labels per
input file, so two `.ql` files collide and `alink.sh` says so.

Next in line is multiple translation units, then a larger runtime (including a
float-printing helper, since the runtime still only prints integers).
`FUTURE.md` is the list, kept current.

## Licenses

The root `LICENSE` (GPLv3) covers this repository's own files — the runtime,
the link step, the tests and the documents. The submodules carry their own:
`qbe/` is MIT, `cproc/` is ISC.
