/* A heap-allocated array with malloc/free. */
#include "../cproc-tests/artisa.h"

int main(void) {
	long *p;
	long sum;
	int i;

	p = malloc(10 * sizeof(long));
	if (p == 0)
		return 1;
	for (i = 0; i < 10; i++)
		p[i] = (i + 1) * (i + 1);
	sum = 0;
	for (i = 0; i < 10; i++)
		sum = sum + p[i];
	print_int(sum);
	putchar('\n');
	free(p);
	return 0;
}
