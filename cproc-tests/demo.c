/* A program written the way you would write one: only the three runtime
 * routines that exist (putchar, puts, print_int), no stdio.  It is also the
 * shape that caught two comparison bugs -- a sieve, a switch on a computed
 * value, recursion, writable globals and a ROM string. */
#include "../runtime/artisa.h"

/* writable globals: must survive in RAM across calls */
int counter;
long total;
char *greeting = "artisa speaks C";

/* a zeroed global array, used as a sieve */
static char composite[200];
int primes[50];

int is_prime_sieve(int n) {
	int i, j, k;

	for (i = 0; i < n; i++)
		composite[i] = 0;
	k = 0;
	for (i = 2; i < n; i++) {
		if (composite[i])
			continue;
		primes[k] = i;
		k = k + 1;
		for (j = i * 2; j < n; j = j + i)
			composite[j] = 1;
	}
	return k;
}

long fib(int n) {
	if (n < 2)
		return n;
	return fib(n - 1) + fib(n - 2);
}

/* walk a ROM string byte by byte, no strlen */
long slen(const char *s) {
	long n = 0;

	while (s[n] != 0)
		n = n + 1;
	return n;
}

int main(void) {
	int n, i;
	long f;

	n = is_prime_sieve(200);
	puts(greeting);
	print_int(n);
	putchar(' ');
	print_int(slen(greeting));
	putchar('\n');

	for (i = 0; i < 10; i++)
		counter = counter + 1;
	total = fib(15);
	print_int(counter);
	putchar(' ');
	print_int(total);
	putchar(' ');

	switch (n % 3) {
	case 0: puts("zero"); break;
	case 1: puts("one"); break;
	default: puts("many");
	}
	print_int(primes[0] + primes[n - 1]);
	putchar('\n');
	return 0;
}
