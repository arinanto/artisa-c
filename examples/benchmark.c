/* Deterministic workbench for ArtVM: fixed loops, fixed data, no devices.
 *
 * Every phase does a fixed amount of work and depends on no entropy source,
 * clock, or host state, so two runs -- on the same VM or different versions --
 * execute exactly the same guest instructions, take the same branches, and
 * print the same checksum.  Compare the VM's `Cycles:` count for correctness
 * and its wall time (or host cycles/instructions) for speed.
 *
 * The phases cover the instruction mix a VM change tends to move:
 *   alu   64-bit multiply/add/xor/shift in registers
 *   sort  heapsort over a 4096-element array (loads, stores, branches, calls)
 *   sieve sieve of Eratosthenes over 65536 bytes (byte memory traffic)
 *   crc   FNV-1a over a fixed 16 KiB buffer (byte loads + multiplies)
 *   fp    32x32 double matrix multiply (floating point)
 *   fib   recursive fibonacci(30) (calls, returns, stack traffic)
 *
 * The workload is sized to run for about twelve seconds on the current
 * interpreter (5,408,058,589 guest instructions), so give it a larger budget
 * than the default:
 *
 *   ./cproc/cproc -S -o /tmp/benchmark.ql examples/benchmark.c
 *   ./alink.sh -o /tmp/benchmark.asm /tmp/benchmark.ql
 *   ../artvm/target/release/artvm asm /tmp/benchmark.asm --run -c 20000000000
 */
#include "../runtime/artisa.h"

#define ALU_ITERS  30000000L
#define SORT_ROUNDS 300L
#define SIEVE_ROUNDS 240L
#define CRC_ROUNDS  1500L
#define FP_ROUNDS   650L
#define FIB_N       35

#define DATA_N 4096
#define BYTE_N 16384
#define MAT_N  32

static unsigned long data[DATA_N];
static unsigned char buf[BYTE_N];
static unsigned char sieve[65536];

static double ma[MAT_N * MAT_N];
static double mb[MAT_N * MAT_N];
static double mc[MAT_N * MAT_N];

/* ---- alu: long multiply/add/xor/shift, no memory inside the loop ---- */
static unsigned long bench_alu(long iters) {
	unsigned long x = 0x243f6a8885a308d3UL;
	unsigned long y = 0x13198a2e03707344UL;
	unsigned long z = 0xa4093822299f31d0UL;
	long i;

	for (i = 0; i < iters; i++) {
		x = x * 6364136223846793005UL + 1442695040888963407UL;
		y = y ^ (x >> 29);
		y = (y << 17) | (y >> 47);
		z = z + y;
		z = z ^ (z >> 23);
		x = x + (z << 7);
	}
	return x ^ y ^ z;
}

/* ---- sort: heapsort over a deterministically refilled array ---- */
static void fill_data(unsigned long seed) {
	unsigned long x = seed;
	long i;

	for (i = 0; i < DATA_N; i++) {
		x = x * 6364136223846793005UL + 1442695040888963407UL;
		data[i] = x ^ (x >> 31);
	}
}

static void sift_down(long start, long end) {
	long root = start;
	long child, swap;
	unsigned long tmp;

	while (root * 2 + 1 <= end) {
		child = root * 2 + 1;
		swap = root;
		if (data[swap] < data[child])
			swap = child;
		if (child + 1 <= end && data[swap] < data[child + 1])
			swap = child + 1;
		if (swap == root)
			return;
		tmp = data[root];
		data[root] = data[swap];
		data[swap] = tmp;
		root = swap;
	}
}

static unsigned long bench_sort(long rounds) {
	long r, start, end;
	long i;
	unsigned long sum;

	for (r = 0; r < rounds; r++) {
		fill_data(0x9e3779b97f4a7c15UL + (unsigned long)r);
		start = (DATA_N - 2) / 2;
		while (start >= 0) {
			sift_down(start, DATA_N - 1);
			start = start - 1;
		}
		end = DATA_N - 1;
		while (end > 0) {
			unsigned long tmp = data[end];
			data[end] = data[0];
			data[0] = tmp;
			end = end - 1;
			sift_down(0, end);
		}
	}
	sum = 0;
	for (i = 0; i < DATA_N; i++)
		sum = sum * 31UL + data[i];
	return sum;
}

/* ---- sieve: byte array, fixed limit ---- */
static long bench_sieve(long rounds) {
	long r, i, j, count;
	long total = 0;

	for (r = 0; r < rounds; r++) {
		for (i = 0; i < 65536; i++)
			sieve[i] = 1;
		sieve[0] = 0;
		sieve[1] = 0;
		for (i = 2; i * i < 65536; i++) {
			if (sieve[i]) {
				for (j = i * i; j < 65536; j = j + i)
					sieve[j] = 0;
			}
		}
		count = 0;
		for (i = 0; i < 65536; i++)
			count = count + sieve[i];
		total = total + count;
	}
	return total;
}

/* ---- crc: byte loads + 64-bit multiply over a fixed buffer ---- */
static void fill_buf(void) {
	unsigned long x = 0x123456789abcdef0UL;
	long i;

	for (i = 0; i < BYTE_N; i++) {
		x = x * 6364136223846793005UL + 1442695040888963407UL;
		buf[i] = (unsigned char)(x >> 32);
	}
}

static unsigned long bench_crc(long rounds) {
	unsigned long h = 1469598103934665603UL;
	long r, i;

	for (r = 0; r < rounds; r++) {
		for (i = 0; i < BYTE_N; i++) {
			h = h ^ (unsigned long)buf[i];
			h = h * 1099511628211UL;
		}
	}
	return h;
}

/* ---- fp: double matrix multiply ---- */
static void fill_matrices(void) {
	long i, j;
	long a, b;

	for (i = 0; i < MAT_N; i++) {
		for (j = 0; j < MAT_N; j++) {
			a = (i * 37 + j * 19) % 101;
			b = (i * 13 + j * 29) % 103;
			ma[i * MAT_N + j] = (double)a / 101.0;
			mb[i * MAT_N + j] = (double)b / 103.0;
			mc[i * MAT_N + j] = 0.0;
		}
	}
}

static unsigned long bench_fp(long rounds) {
	long r, i, j, k;
	double s;
	long sum;

	for (r = 0; r < rounds; r++) {
		for (i = 0; i < MAT_N; i++) {
			for (j = 0; j < MAT_N; j++) {
				s = 0.0;
				for (k = 0; k < MAT_N; k++)
					s = s + ma[i * MAT_N + k] * mb[k * MAT_N + j];
				mc[i * MAT_N + j] = s + (double)r * 0.000001;
			}
		}
	}
	sum = 0;
	for (i = 0; i < MAT_N * MAT_N; i++)
		sum = sum ^ (long)(mc[i] * 1000000.0);
	return (unsigned long)sum;
}

/* ---- fib: recursive calls and stack traffic ---- */
static unsigned long fib(int n) {
	if (n < 2)
		return (unsigned long)n;
	return fib(n - 1) + fib(n - 2);
}

static void print_hex(unsigned long v) {
	int shift = 60;
	long left = 16;
	unsigned long d;

	while (left > 0) {
		d = (v >> shift) & 15UL;
		if (d < 10)
			putchar((int)d + '0');
		else
			putchar((int)d + 'a' - 10);
		shift = shift - 4;
		left = left - 1;
	}
}

int main(void) {
	unsigned long h, v;
	long i;

	fill_buf();
	fill_matrices();

	h = 0xcbf29ce484222325UL;

	v = bench_alu(ALU_ITERS);
	print_hex(v);
	putchar('\n');
	h = (h ^ v) * 1099511628211UL;

	v = bench_sort(SORT_ROUNDS);
	print_hex(v);
	putchar('\n');
	h = (h ^ v) * 1099511628211UL;

	i = bench_sieve(SIEVE_ROUNDS);
	print_hex((unsigned long)i);
	putchar('\n');
	h = (h ^ (unsigned long)i) * 1099511628211UL;

	v = bench_crc(CRC_ROUNDS);
	print_hex(v);
	putchar('\n');
	h = (h ^ v) * 1099511628211UL;

	v = bench_fp(FP_ROUNDS);
	print_hex(v);
	putchar('\n');
	h = (h ^ v) * 1099511628211UL;

	v = fib(FIB_N);
	print_hex(v);
	putchar('\n');
	h = (h ^ v) * 1099511628211UL;

	print_hex(h);
	putchar('\n');
	return 0;
}
