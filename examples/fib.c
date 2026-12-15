/* Recursion and 64-bit integers. */
#include "../cproc-tests/artisa.h"

long fib(int n) {
	if (n < 2)
		return n;
	return fib(n - 1) + fib(n - 2);
}

int main(void) {
	int i;

	for (i = 0; i <= 10; i++) {
		if (i > 0)
			putchar(' ');
		print_int(fib(i));
	}
	putchar('\n');
	return 0;
}
