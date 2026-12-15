# cproc — what this fork adds

`cproc/` is upstream cproc plus one target. cproc already abstracts targets, so
most of the work is a table entry: a `struct target`, a branch in the driver,
and a case in `configure`. The second half — making data mutability visible to
the backend and aliasing `float` to `double` — touches a few shared lines, all
gated on target flags so the other targets emit byte-identical output.

| | |
| --- | --- |
| Upstream | `https://git.sr.ht/~mcf/cproc` (mirrors on GitHub and Codeberg), ISC |
| Base | upstream `master` at `d1c53dd` ("qbe: Use extern for globals with external linkage", 2026-06-02) |
| Branch | `artisa` |
| Tip | `80a1deb` |
| Diff | **71 added lines, 5 removed, 7 files** |
| Submodule of | `artisa-c/`, branch `artisa` |

`FUTURE.md` is the state of the work and what is next; this file is the
reference for **what was patched and why**, which is what a rebase needs.

## 1. The target entry (`targ.c`)

`struct target` is upstream's small table entry — `name`, `typevalist`,
`typewchar`, `signedchar` — plus two artisa-only flags, `sections` (§4) and
`floatisdouble` (§5). `targinit()` **dereferences `typevalist`
unconditionally** (`typeadjust(targ->typevalist, …)`), so it cannot be left
null even though artisa has no variadics; a void pointer is the placeholder:

```c
	{
		.name = "artisa",
		.typevalist = &(struct type){
			.kind = TYPEPOINTER, .prop = PROPSCALAR,
			.align = 8, .size = 8,
			.base = &typevoid,
		},
		.typewchar = &typeint,
		.signedchar = 1,      /* like x86_64; int8_t expects it */
		.sections = 1,        /* the second commit; see §4 */
		.floatisdouble = 1,   /* f64 bank only; see §5 */
	},
```

`char` signedness is free on ArtISA — the ISA has both `rmb` (zero-extend) and
`rmbs` (sign-extend) — so it is the frontend's choice alone.

## 2. The driver branch (`driver.c`)

After the `riscv64-` arm, before the `fatal`:

```c
	} else if (hasprefix(target, "artisa-")) {
		/* the internal name and the QBE backend name coincide */
		arch = "artisa";      /* -t passed to cproc-qbe, must match .name */
		qbearch = "artisa";   /* -t passed to qbe */
	}
```

Unlike the host targets, where the cproc-internal architecture name and QBE's
backend name differ (`riscv64` vs `rv64`), here they are the same word.

## 3. The `configure` case

`config.h` is gitignored and `configure` fails on an unknown target ("please
create config.h manually"), so the build configuration has to be reproducible
from the tree. It is a case, not a committed template:

```sh
./configure --target=artisa-unknown-elf --with-qbe=$PWD/../qbe/qbe
make
```

`configure` overwrites `config.h` and `config.mk`, so the host build and the
artisa build are the same tree in two states, not two directories; running
`./configure` with no arguments restores the host one. Three details:

- model `lp64`, so the `__LP64__`, `__SIZEOF_LONG__`, `__SIZEOF_POINTER__`,
  `__SIZEOF_SIZE_T__` and `__SIZEOF_PTRDIFF__` defines come from the shared
  case;
- `--with-cpp` defaults to the host `cpp` — the preprocessor is target
  independent here, and there is no `artisa-<triple>-toolchain` to delegate to;
- `--with-qbe` is **required** and fails loudly if missing, because a stock QBE
  has no `artisa` target. The `artisa-c` Makefile reconfigures only when
  `config.h` is missing, for another target, or naming another qbe.

## 4. Data sections and the `.ram` marker

The second commit is the interesting one, and it exists because of a limitation
in QBE's IL rather than in cproc.

ArtISA has ROM and RAM at different address tags: read-only data must be a ROM
label, writable data must be `r29 + offset`, and those are different instruction
sequences. QBE's IL has **no mutability bit**, and — decisively — the reference
is emitted *before* the datum's section is known:

```
function w $f() { %.1 =w loadw extern $g ... }
export data $g = align 4 { w 7, }
```

So the backend cannot work out, at the point it emits `f`, whether `g` is
writable. Inferring it from stores in the code is unsound (`&g` taken and
written through looks like a plain load). The frontend knows and has to say so,
in two forms:

| Edit | What it emits |
| ---- | ------------- |
| `cc.h`: `struct target.sections` | off for every target but artisa; every change below is gated on it |
| `emitdata`: section prefix | `section ".rodata"` when `d->qual & QUALCONST`, else `section ".data"` (the IL already carries section linkage — QBE's `parse.c` `Tsection`, `Lnk.sec`) |
| `stringdecl`: mark literals const | so `"…"` lands in ROM instead of RAM; `d->qual` feeds nothing else for an anonymous literal |
| `mkglobal` + `emitname`: `VALUE_RAM` | a non-const object's symbol is emitted with a `.ram` suffix: `$g.ram` |

The suffix is the part that is a *workaround*, and it should be read as one: the
symbol name is the only carrier available at a reference site. The backend turns
it into `mov rd, r29; addi rd, #(datum - __data_start)`; placement followed the
section. `QBE_README.md` §3.6 has the receiving end, and §3.7 there records why
customasm's `#bank` was not used instead.

### Why the predicate is `d->qual`

Measured, not assumed. `d->type->qual` describes *the base type* (per `cc.h`),
so on a pointer it says what is pointed at, not whether the pointer itself is
const:

```
const int c     declqual=2  typequal=0   -> ROM
int g           declqual=0  typequal=0   -> RAM
char buf[]="x"  declqual=0  typequal=0   -> RAM (writable, correctly)
const char *p   declqual=0  typequal=2   -> RAM (the *pointer* is writable)
```

Testing `d->type->qual` would have put the mutable `p` in ROM and trapped the
first `p = …`. String literals need their own rule because C types them `char[]`,
not `const char[]` — hence `stringdecl`.

## 5. `float` is `double` (`target.floatisdouble`)

ArtISA has an f64 bank and no f32 at all, so the backend has no `Ks` (QBE
single-precision) emission path — it dies on `%s`/`Ks` rather than rounding
silently. cproc therefore aliases C `float` to `double` when the target sets
`floatisdouble`: three frontend sites consult the flag and return `typedouble`
instead of `typefloat`.

| Site | What changes on artisa |
| ---- | ---------------------- |
| `decl.c` `SPECFLOAT` | `float` declarations name `typedouble` (size/align 8) |
| `expr.c` `f`-suffixed literal | `1.5f` gets type `typedouble` |
| `expr.c` `__builtin_inff`/`__builtin_nanf` | result type is `typedouble` |

Nothing downstream needs to know: `type->size` is 8, `qbetype()` returns `d`,
casts between `float` and `double` disappear as identical types, and every
float operation reaches QBE in class `d`. Other targets leave the flag off and
keep their own 4-byte `float`; the 196 `runtests` golden files run forced to
`-t x86_64-sysv`, so they fence the flag.

## 6. What the patch deliberately does not do

- No IL or ABI change, no new command-line options on the artisa path.
- No single-precision type: `float` is aliased to `double`, so there is no f32
  mode and `sizeof(float) == 8` on artisa by design.
- No variadics: `typevalist` is a valid placeholder, and the backend rejects
  `%…` vararg instructions rather than mis-emitting.
- `__attribute__((section("…")))` stays the *user's* to write (upstream's
  `attr.c` parses it); the automatic `.data`/`.rodata` split is ours.
- Nothing is enabled for the other three targets. `runtests` forces
  `-t x86_64-sysv` on everything without a `+arch` suffix, so the 196 golden
  files are the fence around the gate.

## 7. Upstream reality, and keeping the patch rebasable

Checked 13-12-2026, because the earlier worry was "core changes make updates
hard":

- **cproc has never published a release or a tag.** `git ls-remote --tags` on
  the sr.ht repo returns branches only (`master`, `vla`, `blit`, …), and the
  GitHub mirror has no tags and no releases. There is no version to update to;
  distro packaging invents one from date and commit (`20260601_d1c53dd`,
  `0_pre20260527`, `0_git20260427`).
- Activity is bursty and single-authored: ~94 commits in the twelve months to
  2026-12-13, 11 in the twelve before, with 40 of them in six weeks between
  2026-04-23 and 2026-06-02. Nothing since 2026-06-02.

So updating means rebasing onto `master`, and the risk is conflict drift, not
version churn. What keeps that cheap:

- **Small commits, not one.** `42d09ce` is the target (33 lines: `configure`,
  `driver.c`, `targ.c`); `4f60af1` is the sections work (29 lines: `cc.h`,
  `decl.c`, `qbe.c`, `targ.c`); `80a1deb` is the float alias (§5, 9 added and
  4 changed lines across `cc.h`, `decl.c`, `expr.c`, `targ.c`). Any one can be
  dropped without losing the others.
- **Everything optional is gated on a target flag** (`targ->sections` or
  `targ->floatisdouble`), so a conflicted hunk is small and the semantics are
  "off unless the target asks".
- **`targ.c` is upstream's own extension seam.** Upstream added an
  `x86_64-apple` target on 2026-04-25 (`1549c6dd`), by the same mechanism, so a
  new target is in-scope for them — which is also why this would be a
  reasonable patch to send to `~mcf/cproc` if it ever matters.
- **`qbe.c` and `decl.c` are the warm files** in this tree (the codegen backend
  and the declaration machinery). Those are where a rebase is most likely to
  hurt; the changes there are 18 lines in `qbe.c` and 8 in `decl.c`.

## 8. Verifying

```sh
cd cproc && ./configure --target=artisa-unknown-elf --with-qbe=$PWD/../qbe/qbe
make
./runtests                 # 196/196; forced to -t x86_64-sysv, so the gate is fenced
./cproc -emit-qbe -o /tmp/x.il prog.c   # inspect the IL: sections and .ram
```

End to end (needs `artisa-c` and `artvm`):

```sh
cd .. && make check        # 30 qbe-tests, 196 cproc tests, six C programs on the VM
```

## 9. Licence

Upstream cproc is ISC; the patch carries the same licence as the rest of
`cproc/`. The GPLv3 `LICENSE` at `artisa-c/` covers this repository's own files
(runtime, link step, tests, documents), not the submodule.
