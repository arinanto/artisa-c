/* Arrays, pointers, loops and a function that mutates its argument. */
#include "../cproc-tests/artisa.h"

void sort(int *a, int n) {
	int i, j, v;

	for (i = 1; i < n; i++) {
		v = a[i];
		j = i - 1;
		while (j >= 0 && a[j] > v) {
			a[j + 1] = a[j];
			j = j - 1;
		}
		a[j + 1] = v;
	}
}

int main(void) {
	int a[8];
	int i;

	a[0] = 42; a[1] = 7; a[2] = 19; a[3] = 3;
	a[4] = 88; a[5] = 1; a[6] = 25; a[7] = 11;
	sort(a, 8);
	for (i = 0; i < 8; i++) {
		if (i > 0)
			putchar(' ');
		print_int(a[i]);
	}
	putchar('\n');
	return 0;
}
