/* Double-precision floats through cproc -> QBE -> the VM.
 *
 * ArtISA has one floating-point type, f64, so C `float` is an alias of
 * `double` (sizeof(float) == sizeof(double) == 8) and every float operation
 * reaches QBE as `d`.  The runtime still has only integer printing, so the
 * test observes doubles after truncating conversions, comparisons and a bit
 * view of -0.0.  Expected output:
 *
 *     8 8 1
 *     110 25 15 20 22 37
 *     0 1 0 0 0 0 1 1 1
 *     4000000000 125 250 375 2 19 0 1 4
 */
#include "../runtime/artisa.h"

double g = 1.5;          /* writable global in RAM */
static double sg = 2.25;
const double cg = 3.75;  /* read-only global in ROM */
double arr[3];

double mix(int a, double x, long b, double y) {
	double t = (double)a + x;
	double u = (double)b + y;
	return t + u;
}

double rec(int n, double acc) {
	if (n <= 0)
		return acc;
	return rec(n - 1, acc + 0.5);
}

double pick(int c, double x, double y) {
	return c ? x : y;
}

int main(void) {
	double z = 0.0;
	double nan = z / z;
	double nz = -0.0;
	float f01 = 0.1f, f02 = 0.2f;
	unsigned long bits;
	union { double d; unsigned long u; } pun;
	int i;

	print_int(sizeof(float));
	putchar(' ');
	print_int(sizeof(double));
	putchar(' ');
	print_int(f01 + f02 != 0.3);
	putchar('\n');

	print_int((long)(mix(3, 1.5, 4, 2.5) * 10));
	putchar(' ');
	print_int((long)(rec(5, 0.0) * 10));
	putchar(' ');
	print_int((long)(g * 10));
	putchar(' ');
	g = g + 0.5;
	print_int((long)(g * 10));
	putchar(' ');
	print_int((long)(sg * 10));
	putchar(' ');
	print_int((long)(cg * 10));
	putchar('\n');

	print_int(nan == nan);
	putchar(' ');
	print_int(nan != nan);
	putchar(' ');
	print_int(nan < 1.0);
	putchar(' ');
	print_int(nan > 1.0);
	putchar(' ');
	print_int(nan <= 1.0);
	putchar(' ');
	print_int(nan >= 1.0);
	putchar(' ');
	print_int(z == nz);
	putchar(' ');
	print_int(!z);
	putchar(' ');
	print_int(-1.5 + 1.5 == 0.0);
	putchar('\n');

	print_int((unsigned long)(unsigned int)4000000000.0);
	putchar(' ');
	arr[0] = 1.25;
	arr[1] = 2.5;
	arr[2] = arr[0] + arr[1];
	for (i = 0; i < 3; i++) {
		print_int((long)(arr[i] * 100));
		putchar(' ');
	}
	print_int((long)(pick(1, 2.0, 9.0)));
	putchar(' ');
	print_int((long)(pick(0, 2.0, 9.0) + 10.0));
	putchar(' ');
	print_int(!1.0);
	putchar(' ');
	pun.d = nz;
	bits = pun.u;
	print_int(bits == 0x8000000000000000UL);
	putchar(' ');
	print_int((long)(-(-4.5)));
	putchar('\n');
	return 0;
}
