/* AES-128 (FIPS 197) encryption in C: key expansion and CIPHER(), checked
 * against the two published vectors in one image.
 *
 *   1. FIPS 197 Appendix B: key 2b7e1516..4f3c, input 3243f6a8..0734.
 *   2. FIPS 197 (2001) Appendix C.1: key 000102..0f, input 00112233..eeff.
 *
 * Expected stdout, thirteen lines: the 176-byte key schedule of the first
 * key (eleven lines of 16 bytes), then the two ciphertexts (one line each):
 *
 *   2b 7e 15 16 28 ae d2 a6 ab f7 15 88 09 cf 4f 3c
 *   a0 fa fe 17 88 54 2c b1 23 a3 39 39 2a 6c 76 05
 *   f2 c2 95 f2 7a 96 b9 43 59 35 80 7a 73 59 f6 7f
 *   3d 80 47 7d 47 16 fe 3e 1e 23 7e 44 6d 7a 88 3b
 *   ef 44 a5 41 a8 52 5b 7f b6 71 25 3b db 0b ad 00
 *   d4 d1 c6 f8 7c 83 9d 87 ca f2 b8 bc 11 f9 15 bc
 *   6d 88 a3 7a 11 0b 3e fd db f9 86 41 ca 00 93 fd
 *   4e 54 f7 0e 5f 5f c9 f3 84 a6 4f b2 4e a6 dc 4f
 *   ea d2 73 21 b5 8d ba d2 31 2b f5 60 7f 8d 29 2f
 *   ac 77 66 f3 19 fa dc 21 28 d1 29 41 57 5c 00 6e
 *   d0 14 f9 a8 c9 ee 25 89 e1 3f 0c c8 b6 63 0c a6
 *   39 25 84 1d 02 dc 09 fb dc 11 85 97 19 6a 0b 32
 *   69 c4 e0 d8 6a 7b 04 30 d8 cd b7 80 70 b4 c5 5a
 *
 * The hand-written assembly version folds SubBytes, ShiftRows and MixColumns
 * into four T-tables and keeps the state in four 32-bit column words. This C
 * version keeps the state as sixteen bytes in FIPS column-major order and
 * uses the plain S-box and xtime, which is the direct reading of FIPS 197
 * section 5.1 and needs no generated tables beyond the S-box.
 *
 * Not implemented, deliberately: decryption, AES-192/256, and any mode of
 * operation -- this is CIPHER() on one block.
 */
#include "../runtime/artisa.h"

static const unsigned char sbox[256] = {
	0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
	0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
	0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
	0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
	0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
	0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
	0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
	0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
	0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
	0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
	0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
	0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
	0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
	0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
	0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
	0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

/* Multiply by x in GF(2^8), modulo x^8 + x^4 + x^3 + x + 1 (0x11b). */
static unsigned char xtime(unsigned char x) {
	unsigned char hi;

	hi = (unsigned char)(x >> 7);
	return (unsigned char)((x << 1) ^ (0x1b * hi));
}

/* FIPS 197 section 5.2: 44 words (176 bytes) into rk. */
static void key_expand(const unsigned char *key, unsigned char *rk) {
	unsigned char t[4];
	unsigned char rcon;
	unsigned char tmp;
	int i, j, word;

	for (i = 0; i < 16; i++)
		rk[i] = key[i];
	rcon = 1;
	for (word = 4; word < 44; word++) {
		for (j = 0; j < 4; j++)
			t[j] = rk[(word - 1) * 4 + j];
		if ((word & 3) == 0) {
			/* RotWord, SubWord, then Rcon in the low byte */
			tmp = t[0];
			t[0] = t[1];
			t[1] = t[2];
			t[2] = t[3];
			t[3] = tmp;
			for (j = 0; j < 4; j++)
				t[j] = sbox[t[j]];
			t[0] = (unsigned char)(t[0] ^ rcon);
			rcon = xtime(rcon);
		}
		for (j = 0; j < 4; j++)
			rk[word * 4 + j] = (unsigned char)(rk[(word - 4) * 4 + j] ^ t[j]);
	}
}

static void sub_bytes(unsigned char *s) {
	int i;

	for (i = 0; i < 16; i++)
		s[i] = sbox[s[i]];
}

/* Row r shifts left by r columns; state index is 4*column + row. */
static void shift_rows(unsigned char *s, unsigned char *t) {
	int r, c, i;

	for (c = 0; c < 4; c++)
		for (r = 0; r < 4; r++)
			t[4 * c + r] = s[4 * ((c + r) & 3) + r];
	for (i = 0; i < 16; i++)
		s[i] = t[i];
}

static void mix_columns(unsigned char *s) {
	int c;
	unsigned char a0, a1, a2, a3, t, u;

	for (c = 0; c < 4; c++) {
		a0 = s[4 * c + 0];
		a1 = s[4 * c + 1];
		a2 = s[4 * c + 2];
		a3 = s[4 * c + 3];
		t = (unsigned char)(a0 ^ a1 ^ a2 ^ a3);
		u = a0;
		s[4 * c + 0] = (unsigned char)(a0 ^ t ^ xtime((unsigned char)(a0 ^ a1)));
		s[4 * c + 1] = (unsigned char)(a1 ^ t ^ xtime((unsigned char)(a1 ^ a2)));
		s[4 * c + 2] = (unsigned char)(a2 ^ t ^ xtime((unsigned char)(a2 ^ a3)));
		s[4 * c + 3] = (unsigned char)(a3 ^ t ^ xtime((unsigned char)(a3 ^ u)));
	}
}

static void add_round_key(unsigned char *s, const unsigned char *rk, int round) {
	const unsigned char *k;
	int i;

	k = rk + round * 16;
	for (i = 0; i < 16; i++)
		s[i] = (unsigned char)(s[i] ^ k[i]);
}

/* FIPS 197 section 5.1 CIPHER() with Nr = 10. */
static void aes_cipher(const unsigned char *in, const unsigned char *rk,
                       unsigned char *out) {
	unsigned char s[16], t[16];
	int i, round;

	for (i = 0; i < 16; i++)
		s[i] = in[i];
	add_round_key(s, rk, 0);
	for (round = 1; round <= 9; round++) {
		sub_bytes(s);
		shift_rows(s, t);
		mix_columns(s);
		add_round_key(s, rk, round);
	}
	sub_bytes(s);
	shift_rows(s, t);
	add_round_key(s, rk, 10);
	for (i = 0; i < 16; i++)
		out[i] = s[i];
}

/* Bytes as space-separated hex, 16 per line, newline after the last line. */
static void print_hex(const unsigned char *p, int n) {
	const char *digits = "0123456789abcdef";
	int i, col;
	unsigned char b;

	col = 0;
	for (i = 0; i < n; i++) {
		b = p[i];
		putchar(digits[b >> 4]);
		putchar(digits[b & 15]);
		col = col + 1;
		if (col == 16 || i + 1 == n) {
			putchar('\n');
			col = 0;
		} else {
			putchar(' ');
		}
	}
}

/* FIPS 197 Appendix B / A.1. */
static const unsigned char key_b[16] = {
	0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
	0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c
};
static const unsigned char plain_b[16] = {
	0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
	0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34
};

/* FIPS 197 (2001) Appendix C.1. */
static const unsigned char key_c1[16] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
};
static const unsigned char plain_c1[16] = {
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
};

int main(void) {
	unsigned char rk[176];
	unsigned char out[16];

	key_expand(key_b, rk);
	print_hex(rk, 176);
	aes_cipher(plain_b, rk, out);
	print_hex(out, 16);

	key_expand(key_c1, rk);
	aes_cipher(plain_c1, rk, out);
	print_hex(out, 16);
	return 0;
}
