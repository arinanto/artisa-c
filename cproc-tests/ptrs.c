/* Pointers with static initialisers, in all four combinations.
 *
 *   g   mutable int, RAM    p   mutable pointer to it, RAM -> a RAM address
 *   k   const int, ROM      kp  mutable pointer to it, RAM -> a ROM address
 *   msg mutable pointer to a string literal, RAM -> a ROM address
 *
 * The pointer values are constants of the image: crt0 puts r29 at a fixed
 * address, so `&g` is `0x0100_0000_0001_0000 + (g - __data_start)` and needs no
 * start-up relocation.  A ROM address is just the image offset.
 *
 * Expected output:
 *
 *   42
 *   ok
 *   5
 */
#include "../runtime/artisa.h"

int g = 41;
int *p = &g;
const int k = 5;
const int *kp = &k;
const char *msg = "ok";

int main(void) {
	*p = *p + 1;
	print_int(*p);
	putchar('\n');
	puts(msg);
	print_int(*kp);
	putchar('\n');
	return 0;
}
