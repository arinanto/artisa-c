/* Mutable data: the RAM half of the data model.
 *
 * `g` is initialised, so crt0 copies it from the image to r29; `t` is
 * zero-initialised, and RAM already boots zeroed, so nothing copies it;
 * `s` is static, so it has internal linkage and a mangled name.
 *
 * Expected output:
 *
 *   8
 *   42
 *   7
 */
#include "../runtime/artisa.h"

int g = 7;
int t;
static int s = 100;

int bump(void) {
	g = g + 1;
	t = 42;
	s = s - 93;
	return g;
}

int main(void) {
	print_int(bump());
	putchar('\n');
	print_int(t);
	putchar('\n');
	print_int(s);
	putchar('\n');
	return 0;
}
