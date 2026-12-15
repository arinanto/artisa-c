/* RSA-2048 key generation in C, the C counterpart of the hand-written
 * abn.inc/abn.impl/rsa.asm program.
 *
 * p and q are 1024-bit probable primes, n = p*q, and d = e^-1 mod phi with
 * e = 65537. The public and private halves are printed as base64 of the
 * big-endian integer, one field per line, followed by the benchmark counters:
 *
 *     PUBLIC / n=... / e=...
 *     PRIVATE / d=... / p=... / q=...
 *     STATS / mr=... / montmul=...
 *
 * The arithmetic is the same plan as the assembly library: Montgomery
 * multiplication for modular exponentiation, a 4-bit window, a sieve over a
 * window of odd candidates, and six Miller-Rabin bases. The difference is the
 * limb width: ArtISA's `mul` returns both halves of a 128-bit product, but C
 * has no 128-bit integer type, so this version uses 32-bit limbs stored in
 * 64-bit words. A product a*b fits in an unsigned long, and
 * T[j] + a*b + carry is at most 2^64 - 1, so no carry flag is needed.
 * NL is therefore 32 limbs for 1024 bits and NL2 is 64 for 2048 bits.
 *
 * Memory: the small working buffers are normal globals, but the megabyte-scale
 * sieve, prime table and window are addressed directly in RAM. The C toolchain
 * caps declared writable data at 256 KiB (and the heap at 64 KiB), while the
 * assembly program uses the low RAM offsets for the same structures. The raw
 * area used here is 4 MiB into RAM, well clear of r29's data blob and the
 * stack at the top of RAM.
 */
#include "../runtime/artisa.h"

typedef unsigned long ul;

#define NL       32              /* 32-bit limbs in a 1024-bit number */
#define NL2      64              /* limbs in a 2048-bit number */
#define SIEVEMAX 1048576
#define WINLEN   32768

/* Working buffers, all limbs kept in [0, 2^32). */
static ul N[NL];
static ul R[NL];
static ul T[NL2 + 2];
static ul TAB[17 * NL];
static ul EXP[NL];
static ul CAN[NL];
static ul B1[NL];
static ul BM1[NL];
static ul BAS[NL];
static ul RES[NL];
static ul N1[NL];
static ul P[NL];
static ul Q[NL];
static ul NBUF[NL2];
static ul PHI[NL2];
static ul NUM[NL2 + 1];
static ul DBUF[NL2 + 1];
static ul S1[NL2];
static ul S2[NL2];
static ul SBUF[NL];
static ul EONE[1];
static ul N0INV;
static ul SL_MC;
static ul SL_MRC;
static ul SL_S;
static ul SL_SQ;

/* Runtime values, so the hot loops reload them into registers instead of
 * rebuilding the 32-bit mask and shift count at every use. */
static ul gmask = 0xffffffffUL;
static int gshift = 32;
static int gshift1 = 1;
static int gshift4 = 4;
static int gshift28 = 28;
static int gshift31 = 31;

static unsigned char BBUF[256];

/* Raw RAM addresses for the large structures (see the header comment). */
#define SIEVE_ADDR  0x0100000000400000UL
#define NPRIME_ADDR 0x0100000000510000UL
#define PRIMES_ADDR 0x0100000000520000UL
#define WINDOW_ADDR 0x0100000000600000UL

/* The entropy device: region 0xFF, offset 0, 64 bits per read. */
#define ENTROPY_ADDR 0xFF00000000000000UL

/* ---------------------------------------------------------------------- */
/* Output                                                                  */
/* ---------------------------------------------------------------------- */

static void pstr(const char *s) {
	while (*s != 0) {
		putchar(*s);
		s = s + 1;
	}
}

static void print_hex64(ul v) {
	int shift = 60;
	int left = 16;
	ul d;

	do {
		d = (v >> shift) & 15UL;
		if (d < 10)
			putchar((int)d + '0');
		else
			putchar((int)d + 'a' - 10);
		shift = shift - 4;
		left = left - 1;
	} while (left > 0);
}

/* Big-endian bytes, leading zero bytes trimmed; returns the byte length. */
static long to_be_bytes(const ul *a, long n, unsigned char *dst) {
	unsigned char *out = dst;
	const ul *lp = a + n - 1;
	long started = 0;
	long limbs = n;
	ul v;
	long shift, bytes;
	ul b;

	do {
		v = *lp;
		shift = 24;
		bytes = 4;
		do {
			b = (v >> shift) & 255UL;
			if (b != 0 || started != 0) {
				started = 1;
				*dst = (unsigned char)b;
				dst = dst + 1;
			}
			shift = shift - 8;
			bytes = bytes - 1;
		} while (bytes > 0);
		lp = lp - 1;
		limbs = limbs - 1;
	} while (limbs > 0);
	return (long)(dst - out);
}

static void b64print(const unsigned char *p, long n) {
	const char *map = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	ul b0, b1, b2;
	long rem = n;

	while (rem >= 3) {
		b0 = p[0];
		b1 = p[1];
		b2 = p[2];
		putchar(map[b0 >> 2]);
		putchar(map[((b0 & 3) << 4) | (b1 >> 4)]);
		putchar(map[((b1 & 15) << 2) | (b2 >> 6)]);
		putchar(map[b2 & 63]);
		p = p + 3;
		rem = rem - 3;
	}
	if (rem == 1) {
		b0 = p[0];
		putchar(map[b0 >> 2]);
		putchar(map[(b0 & 3) << 4]);
		putchar('=');
		putchar('=');
	} else if (rem == 2) {
		b0 = p[0];
		b1 = p[1];
		putchar(map[b0 >> 2]);
		putchar(map[((b0 & 3) << 4) | (b1 >> 4)]);
		putchar(map[(b1 & 15) << 2]);
		putchar('=');
	}
}

static void print_num(const ul *a, long n) {
	long len;
	len = to_be_bytes(a, n, BBUF);
	b64print(BBUF, len);
}

/* ---------------------------------------------------------------------- */
/* Limb array primitives                                                   */
/* ---------------------------------------------------------------------- */

static void bzero(ul *p, long n) {
	do {
		*p = 0;
		p = p + 1;
	} while (--n);
}

static void bcopy(ul *dst, const ul *src, long n) {
	do {
		*dst = *src;
		dst = dst + 1;
		src = src + 1;
	} while (--n);
}

static void bfill_rand(ul *p, long n) {
	ul *ent = (ul *)ENTROPY_ADDR;
	ul mask = gmask;
	ul r;
	long pairs = n >> 1;

	do {
		r = *ent;
		p[0] = r & mask;
		p[1] = r >> 32;
		p = p + 2;
	} while (--pairs);
}

/* 1 if a > b, 0 if equal, -1 if a < b (unsigned). */
static long bcmp(const ul *a, const ul *b, long n) {
	ul ai, bi;

	a = a + n - 1;
	b = b + n - 1;
	do {
		ai = *a;
		bi = *b;
		if (ai > bi)
			return 1;
		if (ai < bi)
			return -1;
		a = a - 1;
		b = b - 1;
	} while (--n);
	return 0;
}

static ul badd(const ul *a, const ul *b, ul *r, long n) {
	ul mask = gmask;
	int sh = gshift;
	ul carry = 0;
	ul s;

	do {
		s = *a + *b + carry;
		*r = s & mask;
		carry = s >> sh;
		a = a + 1;
		b = b + 1;
		r = r + 1;
	} while (--n);
	return carry;
}

static ul bsub(const ul *a, const ul *b, ul *r, long n) {
	ul mask = gmask;
	ul borrow = 0;
	ul ai, bi, s;

	do {
		ai = *a;
		bi = *b;
		s = ai - bi - borrow;
		*r = s & mask;
		borrow = (ul)(ai < bi + borrow);
		a = a + 1;
		b = b + 1;
		r = r + 1;
	} while (--n);
	return borrow;
}

static ul shl1(ul *p, long n) {
	ul mask = gmask;
	int s1 = gshift1;
	int s31 = gshift31;
	ul bit = 0;
	ul v;

	do {
		v = *p;
		*p = ((v << s1) | bit) & mask;
		bit = v >> s31;
		p = p + 1;
	} while (--n);
	return bit;
}

static ul shr1(ul *p, long n) {
	int s1 = gshift1;
	int s31 = gshift31;
	ul bit = 0;
	ul v;

	p = p + n - 1;
	do {
		v = *p;
		*p = (v >> s1) | (bit << s31);
		bit = v & 1UL;
		p = p - 1;
	} while (--n);
	return bit;
}

static long tzcnt(const ul *p, long n) {
	long cnt = 0;
	ul v;

	do {
		v = *p;
		if (v != 0) {
			while ((v & 1UL) == 0) {
				v = v >> 1;
				cnt = cnt + 1;
			}
			return cnt;
		}
		cnt = cnt + 32;
		p = p + 1;
		n = n - 1;
	} while (n > 0);
	return cnt;
}

/* ---------------------------------------------------------------------- */
/* Multiplication and squaring                                             */
/* ---------------------------------------------------------------------- */

#define MUL4() \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1;

/* t[0..63] = a * b, a and b are NL = 32 limbs. */
static void mul_full(const ul *a, const ul *b, ul *t) {
	ul mask = gmask;
	int sh = gshift;
	const ul *ap, *bp;
	ul *tp, *row;
	ul ai, carry, s;
	long i, m;

	tp = t;
	m = NL2;
	do {
		*tp = 0;
		tp = tp + 1;
	} while (--m);

	ap = a;
	row = t;
	i = NL;
	do {
		ai = *ap;
		ap = ap + 1;
		bp = b;
		tp = row;
		carry = 0;
		MUL4() MUL4() MUL4() MUL4()
		MUL4() MUL4() MUL4() MUL4()
		*tp = carry;
		row = row + 1;
	} while (--i);
}

#define SQ4() \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1; \
	s = *tp + ai * *bp + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; bp = bp + 1;

/* t[0..63] = a^2, a is NL limbs. Cross terms are accumulated in the triangle
 * (j > i), doubled, then the diagonal a_i^2 is added, as in sqr_full in the
 * assembly library. */
static void sqr_full(const ul *a, ul *t) {
	ul mask = gmask;
	int sh = gshift;
	int sh1 = gshift1;
	int sh31 = gshift31;
	const ul *ap, *bp;
	ul *tp, *row, *diag, *q;
	ul ai, carry, s, bit, v, p, lo, hi;
	long i, steps, cnt, m;

	tp = t;
	m = NL2;
	do {
		*tp = 0;
		tp = tp + 1;
	} while (--m);

	ap = a;
	row = t + 1;
	steps = NL - 1;
	i = NL;
	do {
		ai = *ap;
		ap = ap + 1;
		bp = ap;
		tp = row;
		carry = 0;
		cnt = steps;
		while (cnt >= 4) {
			SQ4()
			cnt = cnt - 4;
		}
		while (cnt > 0) {
			s = *tp + ai * *bp + carry;
			*tp = s & mask;
			carry = s >> sh;
			tp = tp + 1;
			bp = bp + 1;
			cnt = cnt - 1;
		}
		*tp = carry;
		row = row + 2;
		steps = steps - 1;
		i = i - 1;
	} while (i > 0);

	/* double the triangle */
	tp = t;
	bit = 0;
	m = NL2;
	do {
		v = *tp;
		*tp = ((v << sh1) | bit) & mask;
		bit = v >> sh31;
		tp = tp + 1;
	} while (--m);

	/* add the diagonal squares a_i^2 at T[2i], T[2i+1] */
	ap = a;
	diag = t;
	i = NL;
	do {
		ai = *ap;
		ap = ap + 1;
		p = ai * ai;
		lo = p & mask;
		hi = p >> sh;
		s = *diag + lo;
		*diag = s & mask;
		carry = s >> sh;
		diag = diag + 1;
		s = *diag + hi + carry;
		*diag = s & mask;
		carry = s >> sh;
		diag = diag + 1;
		q = diag;
		while (carry != 0) {
			s = *q + carry;
			*q = s & mask;
			carry = s >> sh;
			q = q + 1;
		}
		i = i - 1;
	} while (i > 0);
}

/* ---------------------------------------------------------------------- */
/* Montgomery multiplication                                               */
/* ---------------------------------------------------------------------- */

#define RED4() \
	s = *tp + m * *np + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; np = np + 1; \
	s = *tp + m * *np + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; np = np + 1; \
	s = *tp + m * *np + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; np = np + 1; \
	s = *tp + m * *np + carry; *tp = s & mask; carry = s >> sh; tp = tp + 1; np = np + 1;

/* Reduce the 2*NL-limb product in T into *out. T[2*NL] is the extra carry
 * limb, zeroed by the caller before the product is formed. */
static void mont_red(ul *out) {
	ul mask = gmask;
	int sh = gshift;
	ul n0 = N0INV;
	ul *row, *tp, *np;
	ul m, carry, s, ti;
	long i;
	ul hi;

	row = T;
	i = NL;
	do {
		ti = *row;
		m = (ti * n0) & mask;
		np = N;
		tp = row;
		carry = 0;
		RED4() RED4() RED4() RED4()
		RED4() RED4() RED4() RED4()
		while (carry != 0) {
			s = *tp + carry;
			*tp = s & mask;
			carry = s >> sh;
			tp = tp + 1;
		}
		row = row + 1;
		i = i - 1;
	} while (i > 0);

	/* result is T[NL..2*NL-1], with T[2*NL] possibly carrying the R bit */
	bcopy(R, T + NL, NL);
	hi = T[NL2];
	if (hi != 0 || bcmp(R, N, NL) >= 0)
		bsub(R, N, R, NL);
	bcopy(out, R, NL);
}

static void montmul(const ul *a, const ul *b, ul *out) {
	SL_MC = SL_MC + 1;
	T[NL2] = 0;
	T[NL2 + 1] = 0;
	mul_full(a, b, T);
	mont_red(out);
}

static void montsqr(const ul *a, ul *out) {
	SL_MC = SL_MC + 1;
	T[NL2] = 0;
	T[NL2 + 1] = 0;
	sqr_full(a, T);
	mont_red(out);
}

static void addmod(const ul *a, const ul *b, ul *r) {
	ul carry;

	carry = badd(a, b, r, NL);
	if (carry != 0 || bcmp(r, N, NL) >= 0)
		bsub(r, N, r, NL);
}

/* ---------------------------------------------------------------------- */
/* Modular exponentiation in Montgomery form                               */
/* ---------------------------------------------------------------------- */

static void modexp(void) {
	ul mask = gmask;
	int s4 = gshift4;
	int s28 = gshift28;
	ul *ep;
	ul limb, digit;
	const ul *tp;
	ul *tabp;
	long k, nibbles, limbs;

	bcopy(RES, B1, NL);
	bcopy(TAB + NL, BAS, NL);          /* TAB[1] = f(a) */
	k = 2;
	do {
		tabp = TAB + k * NL;
		montmul(TAB + (k - 1) * NL, BAS, tabp);
		k = k + 1;
	} while (k <= 16);

	ep = EXP + NL - 1;
	limbs = NL;
	do {
		limb = *ep;
		nibbles = 8;                   /* 8 nibbles in a 32-bit limb */
		do {
			digit = (limb >> s28) & 15UL;
			limb = (limb << s4) & mask;
			montsqr(RES, RES);
			montsqr(RES, RES);
			montsqr(RES, RES);
			montsqr(RES, RES);
			if (digit != 0) {
				tp = TAB + digit * NL;
				montmul(RES, tp, RES);
			}
			nibbles = nibbles - 1;
		} while (nibbles > 0);
		ep = ep - 1;
		limbs = limbs - 1;
	} while (limbs > 0);
}

static ul mod_e(const ul *a, long n);

/* ---------------------------------------------------------------------- */
/* Miller-Rabin                                                            */
/* ---------------------------------------------------------------------- */

static void mont_setup(void) {
	ul mask = gmask;
	ul m0, x, t, s;
	long i;

	bcopy(N, CAN, NL);

	/* n0inv = -N[0]^-1 mod 2^32, Newton doubling from one bit (5 steps) */
	m0 = N[0];
	x = 1;
	i = 5;
	do {
		x = (x * (2UL - m0 * x)) & mask;
		i = i - 1;
	} while (i > 0);
	N0INV = (0UL - x) & mask;

	/* f(1) = 0 - N mod R */
	bzero(T, NL);
	bsub(T, N, B1, NL);

	/* f(-1) = 2N mod R */
	bcopy(BM1, N, NL);
	shl1(BM1, NL);

	/* N1 = N - 1 */
	bcopy(N1, N, NL);
	N1[0] = N1[0] - 1;

	/* s = trailing zeros of N-1; EXP = (N-1) >> s */
	s = (ul)tzcnt(N1, NL);
	SL_S = s - 1;
	bcopy(EXP, N1, NL);
	while (s > 0) {
		shr1(EXP, NL);
		s = s - 1;
	}
}

/* base is a small odd prime: 1 if the candidate is a strong probable prime. */
static long mr_round(ul base) {
	ul bit;
	long i, ok;

	SL_MRC = SL_MRC + 1;
	bzero(BAS, NL);

	/* BAS = f(base) by double-and-add over the low 5 bits */
	bit = 16;
	i = 5;
	do {
		addmod(BAS, BAS, BAS);
		if ((base & bit) != 0)
			addmod(BAS, B1, BAS);
		bit = bit >> 1;
		i = i - 1;
	} while (i > 0);

	modexp();

	if (bcmp(RES, B1, NL) == 0)
		return 1;
	if (bcmp(RES, BM1, NL) == 0)
		return 1;

	SL_SQ = SL_S;
	while (SL_SQ != 0) {
		montsqr(RES, RES);
		if (bcmp(RES, BM1, NL) == 0)
			return 1;
		SL_SQ = SL_SQ - 1;
	}
	ok = 0;
	return ok;
}

/* 1 if (CAN-1) is not a multiple of 65537. */
static long cand_ecoprime(void) {
	bcopy(N1, CAN, NL);
	N1[0] = N1[0] - 1;
	if (mod_e(N1, NL) != 0)
		return 1;
	return 0;
}

/* ---------------------------------------------------------------------- */
/* Small-prime sieve, window, and prime generation                         */
/* ---------------------------------------------------------------------- */

static void sieve_init(void) {
	unsigned char *sv = (unsigned char *)SIEVE_ADDR;
	ul *pr = (ul *)PRIMES_ADDR;
	ul *np = (ul *)NPRIME_ADDR;
	ul *wp = (ul *)SIEVE_ADDR;
	long i, j, count, blocks;

	/* zero SIEVEMAX bytes eight at a time */
	blocks = SIEVEMAX >> 3;
	do {
		*wp = 0;
		wp = wp + 1;
		blocks = blocks - 1;
	} while (blocks > 0);

	count = 0;
	i = 2;
	while (i < SIEVEMAX) {
		if (sv[i] == 0) {
			pr[count] = (ul)i;
			count = count + 1;
			if (i * i < SIEVEMAX) {
				j = i * i;
				while (j < SIEVEMAX) {
					sv[j] = 1;
					j = j + i;
				}
			}
		}
		i = i + 1;
	}
	*np = (ul)count;
}

/* Mark WINDOW[k] = 1 when SBUF + 2k has a prime factor below SIEVEMAX. */
static void window_build(void) {
	unsigned char *win = (unsigned char *)WINDOW_ADDR;
	ul *wp = (ul *)WINDOW_ADDR;
	ul *pr = (ul *)PRIMES_ADDR + 1;    /* skip 2 */
	ul *np = (ul *)NPRIME_ADDR;
	ul count = *np - 1;
	ul p, r, k0;
	const ul *lim;
	long blocks, limbs;
	int sh = gshift;

	blocks = WINLEN >> 3;
	do {
		*wp = 0;
		wp = wp + 1;
		blocks = blocks - 1;
	} while (blocks > 0);

	do {
		p = *pr;
		pr = pr + 1;

		/* SBUF mod p, walking limbs from the top */
		r = 0;
		lim = SBUF + NL - 1;
		limbs = NL;
		do {
			r = ((r << sh) + *lim) % p;
			lim = lim - 1;
			limbs = limbs - 1;
		} while (limbs > 0);

		k0 = ((p - r) % p) * ((p + 1) >> 1) % p;
		while (k0 < WINLEN) {
			win[k0] = 1;
			k0 = k0 + p;
		}
		count = count - 1;
	} while (count > 0);
}

static void gen_prime(ul *dest) {
	unsigned char *win = (unsigned char *)WINDOW_ADDR;
	ul mask = gmask;
	int sh = gshift;
	ul *cp;
	ul top, x, v;
	long k, n;
	int ok;

	while (1) {
		bfill_rand(SBUF, NL);
		/* top two bits set: 1024-bit p, and p*q genuinely 2048-bit */
		top = SBUF[NL - 1] | 0xC0000000UL;
		SBUF[NL - 1] = top;
		SBUF[0] = SBUF[0] | 1UL;
		window_build();

		k = 0;
		while (k < WINLEN) {
			if (win[k] == 0) {
				/* CAN = SBUF + 2k */
				bcopy(CAN, SBUF, NL);
				x = (ul)k + (ul)k;
				cp = CAN;
				n = NL;
				while (x != 0 && n > 0) {
					v = *cp + x;
					*cp = v & mask;
					x = v >> sh;
					cp = cp + 1;
					n = n - 1;
				}

				ok = 0;
				if (cand_ecoprime() != 0) {
					mont_setup();
					ok = 1;
					if (mr_round(2) == 0) ok = 0;
					if (ok != 0 && mr_round(3) == 0) ok = 0;
					if (ok != 0 && mr_round(5) == 0) ok = 0;
					if (ok != 0 && mr_round(7) == 0) ok = 0;
					if (ok != 0 && mr_round(11) == 0) ok = 0;
					if (ok != 0 && mr_round(13) == 0) ok = 0;
				}
				if (ok != 0) {
					bcopy(dest, CAN, NL);
					return;
				}
			}
			k = k + 1;
		}
	}
}

/* ---------------------------------------------------------------------- */
/* Final RSA arithmetic                                                    */
/* ---------------------------------------------------------------------- */

/* a mod 65537, walking 32-bit limbs from the top. */
static ul mod_e(const ul *a, long n) {
	ul e = 65537;
	ul r = 0;
	const ul *p = a + n - 1;
	int sh = gshift;

	do {
		r = ((r << sh) + *p) % e;
		p = p - 1;
		n = n - 1;
	} while (n > 0);
	return r;
}

static ul modinv_small(ul a, ul b) {
	long or_, r, ot, t, q, rem, qt, nt;

	or_ = (long)a;
	r = (long)b;
	ot = 0;
	t = 1;
	while (r != 0) {
		q = or_ / r;
		rem = or_ % r;
		or_ = r;
		r = rem;
		qt = q * t;
		nt = ot - qt;
		ot = t;
		t = nt;
	}
	if (ot < 0)
		ot = ot + (long)a;
	return (ul)ot;
}

/* NUM = 1 + K*PHI, one limb wider than PHI. */
static void scale_phi(ul k) {
	ul mask = gmask;
	int sh = gshift;
	const ul *pp = PHI;
	ul *np = NUM;
	ul carry = 0;
	ul p;
	long n = NL2;

	do {
		p = *pp * k + carry;
		*np = p & mask;
		carry = p >> sh;
		pp = pp + 1;
		np = np + 1;
	} while (--n);
	*np = carry & mask;
	NUM[0] = (NUM[0] + 1) & mask;
}

/* DBUF = NUM / 65537; returns the remainder. */
static ul div_e(void) {
	ul rem = 0;
	const ul *np = NUM + NL2;
	ul *dp = DBUF + NL2;
	ul cur, q;
	long n = NL2 + 1;

	do {
		cur = (rem << 32) + *np;
		q = cur / 65537;
		rem = cur - q * 65537;
		*dp = q;
		np = np - 1;
		dp = dp - 1;
		n = n - 1;
	} while (n > 0);
	return rem;
}

/* ---------------------------------------------------------------------- */
/* Main                                                                    */
/* ---------------------------------------------------------------------- */

int main(void) {
	ul u, inv, k, rem;

	SL_MC = 0;
	SL_MRC = 0;
	EONE[0] = 65537UL;

	sieve_init();

	while (1) {
		gen_prime(P);
		gen_prime(Q);
		if (bcmp(P, Q, NL) == 0)
			continue;

		/* n = p*q */
		mul_full(P, Q, NBUF);

		/* phi = (p-1)*(q-1); p and q are odd, so only limb 0 changes */
		bcopy(S1, P, NL);
		S1[0] = S1[0] - 1;
		bcopy(S2, Q, NL);
		S2[0] = S2[0] - 1;
		mul_full(S1, S2, PHI);

		/* u = phi mod e; e divides phi would have no inverse */
		u = mod_e(PHI, NL2);
		if (u == 0)
			continue;

		/* K = e - u^-1 mod e, then DBUF = (1 + K*phi) / e */
		inv = modinv_small(65537UL, u);
		k = 65537UL - inv;
		scale_phi(k);
		rem = div_e();
		if (rem != 0)
			continue;

		puts("PUBLIC");
		pstr("n=");
		print_num(NBUF, NL2);
		putchar('\n');
		pstr("e=");
		print_num(EONE, 1);
		putchar('\n');

		puts("PRIVATE");
		pstr("d=");
		print_num(DBUF, NL2);
		putchar('\n');
		pstr("p=");
		print_num(P, NL);
		putchar('\n');
		pstr("q=");
		print_num(Q, NL);
		putchar('\n');

		puts("STATS");
		pstr("mr=");
		print_hex64(SL_MRC);
		putchar('\n');
		pstr("montmul=");
		print_hex64(SL_MC);
		putchar('\n');
		break;
	}
	return 0;
}
