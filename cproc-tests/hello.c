/* The first compiled C program whose output is a string.
 *
 * A string literal is a data block with a dotted symbol name, so this exercises
 * the whole data path: cproc emits it, QBE's artisa backend turns it into
 * customasm `#d`, and `puts` walks it in ROM.  Expected output:
 *
 *   hello, ROM
 */
#include "../runtime/artisa.h"

int main(void) {
	puts("hello, ROM");
	return 0;
}
