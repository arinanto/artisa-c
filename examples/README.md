# Examples

Small. standalone C programs that run on ArtISA with the current toolchain.
Each one includes `../runtime/artisa.h` for the runtime declarations.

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
| `chacha20.c` | 32-bit unsigned arithmetic, rotations, arrays, ROM tables | RFC 8439 §2.3.2 keystream and §2.4.2 ciphertext, 12 hex lines |
| `aes128.c` | byte-oriented AES-128, key expansion, S-box, GF arithmetic | FIPS 197 Appendix B key schedule + Appendix B/C.1 ciphertexts, 13 hex lines |
| `rsa.c` | 32-bit-limb bignum, Montgomery multiplication, Miller-Rabin, sieve | RSA-2048 `PUBLIC`/`PRIVATE`/`STATS`; needs a larger budget |
| `benchmark.c` | deterministic ALU, sort, sieve, CRC, FP and recursion workload | seven fixed hex checksums; about 12 s, needs a larger budget |

`rsa.c` generates a fresh random key and runs for billions of instructions, so
it needs a larger budget than the default 1G:

```sh
./cproc/cproc -S -o /tmp/rsa.ql examples/rsa.c
./alink.sh -o /tmp/rsa.asm /tmp/rsa.ql
../artvm/target/release/artvm asm /tmp/rsa.asm --run -c 20000000000
```

`benchmark.c` is the predictable alternative: it uses fixed data and loop
counts, reads no devices, and always executes 5,408,058,589 guest instructions
on the current runtime. Run it with a budget above that:

```sh
./cproc/cproc -S -o /tmp/benchmark.ql examples/benchmark.c
./alink.sh -o /tmp/benchmark.asm /tmp/benchmark.ql
time ../artvm/target/release/artvm asm /tmp/benchmark.asm --run -c 20000000000
```

Expected output (seven lines before the VM dump):

```
81da025cd174b54c
1a066f05257e4ddc
000000000017f520
51d28ea3f4f6bfdb
0000000000f7a8c1
00000000008cccc9
1cb963c6bdf14fca
```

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
