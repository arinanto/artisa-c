/* Ladder rung 6: a compiled C program whose output is a number.
 * Expected output: 55 followed by a newline. */
#include "../runtime/artisa.h"

int count(int n) {
	int s = 0, i = 1;

	while (i <= n) {
		s = s + i;
		i = i + 1;
	}
	return s;
}

int main(void) {
	print_int(count(10));
	putchar('\n');
	return 0;
}
