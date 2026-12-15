/* Writable char arrays in RAM, pointer arithmetic and in-place reversal. */
#include "../cproc-tests/artisa.h"

long slen(const char *s) {
	long n;

	n = 0;
	while (s[n] != 0)
		n = n + 1;
	return n;
}

int main(void) {
	const char *src;
	char buf[16];
	int i, n;

	src = "bare metal";
	n = (int)slen(src);
	for (i = 0; i < n; i++)
		buf[i] = src[i];
	buf[n] = 0;
	for (i = 0; i < n / 2; i++) {
		char t;

		t = buf[i];
		buf[i] = buf[n - 1 - i];
		buf[n - 1 - i] = t;
	}
	puts(buf);
	return 0;
}
