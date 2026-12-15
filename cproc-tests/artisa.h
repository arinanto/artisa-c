/* Declarations for the routines in runtime/libc-min.asm. */
int putchar(int c);
int puts(const char *s);
void print_int(long v);
void *malloc(unsigned long n);
void free(void *p);
