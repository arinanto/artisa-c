# Examples

Small. standalone C programs that run on ArtISA with the current toolchain.
Each one includes `../cproc-tests/artisa.h` for the runtime declarations.

```sh
./examples/build.sh hello     # compile, link, run on the VM
```

| File | Shows | Expected output |
| ---- | ----- | --------------- |
| `hello.c` | `puts`, `putchar`, string literals in ROM | `hello from ArtISA` then `!` |
| `fib.c` | recursion, `long`, loops | `0 1 1 2 3 5 8 13 21 34 55` |
| `sort.c` | arrays, pointers, function mutation | `1 3 7 11 19 25 42 88` |
| `float.c` | `double` arithmetic and int casts | `3.75` |
| `malloc.c` | `malloc`, `free`, heap array | `385` |
| `strings.c` | writable `char` buffer, pointer walks | `latem erab` |

## What fits today

The runtime provides `putchar`, `puts`, `print_int`, `malloc`, and `free`.
C features in reach: `char`/`int`/`long`/`unsigned`, `float`/`double` (both
64-bit; `float` aliases `double`), pointers, arrays, functions up to six
arguments, recursion, `if`/`switch`/loops, string and `const` data in ROM,
mutable globals in RAM, and a minimal heap.

Not yet: variadics or `printf`, more than six arguments, structs/unions by
value, VLAs/`alloca`, multiple translation units, `<stdio.h>`/`<string.h>`/
`<stdlib.h>` headers, or float formatting (`float.c` prints scaled integers).
Writable data is capped below 256 KiB, and the heap is capped 64 KiB below the
stack pointer at first allocation.
