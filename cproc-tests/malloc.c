/* Minimal allocator test: alignment, payload integrity, reuse, coalescing,
 * and free(0).  Expected output:
 *
 *   ok
 */
#include "../runtime/artisa.h"

long slen(const char *s) {
	long n = 0;
	while (s[n] != 0)
		n = n + 1;
	return n;
}

int aligned8(void *p) {
	return ((unsigned long)p & 7) == 0;
}

int main(void) {
	char *a, *b, *c, *d;
	long *w;
	long i, ok;

	a = malloc(10);
	b = malloc(100);
	c = malloc(5);
	if (a == 0 || b == 0 || c == 0)
		return 1;
	if (!aligned8(a) || !aligned8(b) || !aligned8(c))
		return 2;

	/* long access through the payload also traps if alignment is wrong */
	w = (long *)malloc(16);
	if (w == 0 || ((unsigned long)w & 7) != 0)
		return 3;
	*w = 0x1122334455667788L;
	if (*w != 0x1122334455667788L)
		return 4;

	/* fill and check each block is independent */
	for (i = 0; i < 10; i++) a[i] = (char)('a' + i);
	for (i = 0; i < 100; i++) b[i] = (char)('A' + i % 26);
	for (i = 0; i < 5; i++) c[i] = (char)('0' + i);
	for (i = 0; i < 10; i++)
		if (a[i] != (char)('a' + i)) return 5;
	for (i = 0; i < 100; i++)
		if (b[i] != (char)('A' + i % 26)) return 6;
	for (i = 0; i < 5; i++)
		if (c[i] != (char)('0' + i)) return 7;

	/* free(a) then the same-size request should reuse a's block */
	free(a);
	d = malloc(10);
	if (d != a)
		return 8;
	free(d);
	free(b);
	free(c);
	free(w);
	free(0);

	/* three adjacent blocks: free two, ask for a size that only fits after
	 * they coalesce (each malloc(32) needs 48 bytes; merged = 96, need 80) */
	a = malloc(32);
	b = malloc(32);
	c = malloc(32);
	if (a == 0 || b == 0 || c == 0)
		return 9;
	free(a);
	free(b);
	d = malloc(64);
	if (d != a)
		return 10;
	free(d);
	free(c);

	/* stress: allocate, write, verify, free in a different order */
	{
		char *p[8];
		for (i = 0; i < 8; i++) {
			p[i] = malloc(24 + i * 8);
			if (p[i] == 0)
				return 11;
			p[i][0] = (char)('0' + i);
		}
		for (i = 0; i < 8; i++)
			if (p[i][0] != (char)('0' + i))
				return 12;
		for (i = 7; i >= 0; i--)
			free(p[i]);
	}
	ok = (malloc(0) == 0) && (slen("") == 0);
	if (!ok)
		return 13;

	puts("ok");
	return 0;
}
