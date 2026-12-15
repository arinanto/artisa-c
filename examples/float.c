/* Double-precision maths, printed as a scaled integer (the runtime has no
 * float formatter yet): hundredths of the average. */
#include "../cproc-tests/artisa.h"

int main(void) {
	double a, b, avg;
	long hundredths;

	a = 2.5;
	b = 5.0;
	avg = (a + b) / 2.0;
	hundredths = (long)(avg * 100.0);
	print_int(hundredths / 100);
	putchar('.');
	print_int(hundredths / 10 % 10);
	print_int(hundredths % 10);
	putchar('\n');
	return 0;
}
