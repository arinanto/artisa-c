/* ChaCha20 (RFC 8439) in C, printing the same two worked examples as the
 * hand-written assembly version:
 *
 *   1. Section 2.3.2: one 64-byte keystream block, printed as hex, four lines
 *      of 16.
 *   2. Section 2.4.2: two blocks of keystream XORed with the RFC's Sunscreen
 *      plaintext (114 bytes), printed as ciphertext, eight lines of 16 with
 *      the last line two bytes.
 *
 * The key is bytes 00..1f in both and both start at counter 1; the nonces
 * differ:
 *
 *   2.3.2   nonce 00:00:00:09:00:00:00:4a:00:00:00:00
 *   2.4.2   nonce 00:00:00:00:00:00:00:4a:00:00:00:00
 *
 * Expected output, twelve lines with a blank one in the middle:
 *
 *   10 f1 e7 e4 d1 3b 59 15 50 0f dd 1f a3 20 71 c4
 *   c7 d1 f4 c7 33 c0 68 03 04 22 aa 9a c3 d4 6c 4e
 *   d2 82 64 46 07 9f aa 09 14 c2 d7 05 d9 8b 02 a2
 *   b5 12 9c d1 de 16 4e b9 cb d0 83 e8 a2 50 3c 4e
 *
 *   6e 2e 35 9a 25 68 f9 80 41 ba 07 28 dd 0d 69 81
 *   e9 7e 7a ec 1d 43 60 c2 0a 27 af cc fd 9f ae 0b
 *   f9 1b 65 c5 52 47 33 ab 8f 59 3d ab cd 62 b3 57
 *   16 39 d6 24 e6 51 52 ab 8f 53 0c 35 9f 08 61 d8
 *   07 ca 0d bf 50 0d 6a 61 56 a3 8e 08 8a 22 b6 5e
 *   52 bc 51 4d 16 cc f8 06 81 8c e9 1a b7 79 37 36
 *   5a f9 0b bf 74 a3 5b e6 b4 0b 8e ed f2 78 5e 42
 *   87 4d
 *
 * ChaCha adds modulo 2^32 while ArtISA's integer ALU is 64-bit. `unsigned
 * int` is 32 bits on this target, so the operations below get the modulo for
 * free from the compiler and the shifts are logical, exactly as the RFC
 * specifies. The rotations are the usual two-shift form; the fixed counts
 * (16/16, 12/20, 8/24, 7/25) are compile-time constants here, so no count
 * registers are needed.
 */
#include "../runtime/artisa.h"

typedef unsigned int u32;

static const u32 sigma[4] = {
	0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u
};

/* Key bytes 00..1f, one little-endian word per four bytes. */
static const u32 key[8] = {
	0x03020100u, 0x07060504u, 0x0b0a0908u, 0x0f0e0d0cu,
	0x13121110u, 0x17161514u, 0x1b1a1918u, 0x1f1e1d1cu
};

static const char hex_digits[] = "0123456789abcdef";

static u32 rotl32(u32 v, int n) {
	return (v << n) | (v >> (32 - n));
}

/* RFC 8439 section 2.1, QUARTERROUND(a, b, c, d). */
static void quarter_round(u32 *x, int a, int b, int c, int d) {
	x[a] = x[a] + x[b];
	x[d] = rotl32(x[d] ^ x[a], 16);
	x[c] = x[c] + x[d];
	x[b] = rotl32(x[b] ^ x[c], 12);
	x[a] = x[a] + x[b];
	x[d] = rotl32(x[d] ^ x[a], 8);
	x[c] = x[c] + x[d];
	x[b] = rotl32(x[b] ^ x[c], 7);
}

/* Fill the initial 16-word state: constants, key, counter, three nonce words. */
static void init_state(u32 *s, u32 counter, u32 n0, u32 n1, u32 n2) {
	int i;

	for (i = 0; i < 4; i++)
		s[i] = sigma[i];
	for (i = 0; i < 8; i++)
		s[4 + i] = key[i];
	s[12] = counter;
	s[13] = n0;
	s[14] = n1;
	s[15] = n2;
}

/* One 64-byte block: 20 rounds on the working state, then add the initial
 * state back word by word (modulo 2^32 via unsigned int). */
static void chacha_block(u32 *out, const u32 *in) {
	u32 x[16];
	int i, r;

	for (i = 0; i < 16; i++)
		x[i] = in[i];

	for (r = 0; r < 10; r++) {
		/* column round */
		quarter_round(x, 0, 4, 8, 12);
		quarter_round(x, 1, 5, 9, 13);
		quarter_round(x, 2, 6, 10, 14);
		quarter_round(x, 3, 7, 11, 15);
		/* diagonal round */
		quarter_round(x, 0, 5, 10, 15);
		quarter_round(x, 1, 6, 11, 12);
		quarter_round(x, 2, 7, 8, 13);
		quarter_round(x, 3, 4, 9, 14);
	}

	for (i = 0; i < 16; i++)
		out[i] = x[i] + in[i];
}

/* ArtISA is little-endian; the RFC serializes each word the same way. */
static void store_le(unsigned char *p, u32 v) {
	p[0] = (unsigned char)(v & 255u);
	p[1] = (unsigned char)((v >> 8) & 255u);
	p[2] = (unsigned char)((v >> 16) & 255u);
	p[3] = (unsigned char)((v >> 24) & 255u);
}

/* Bytes as space-separated hex, 16 per line, newline after the last line. */
static void print_hex(const unsigned char *p, int n) {
	unsigned int b;
	int i, col;

	col = 0;
	for (i = 0; i < n; i++) {
		b = p[i];
		putchar(hex_digits[b >> 4]);
		putchar(hex_digits[b & 15]);
		col = col + 1;
		if (col == 16 || i + 1 == n) {
			putchar('\n');
			col = 0;
		} else {
			putchar(' ');
		}
	}
}

int main(void) {
	u32 state[16], words[16];
	unsigned char bytes[128];
	const char *plaintext;
	int i, blk, off;

	/* Section 2.3.2: the block function, counter 1. */
	init_state(state, 1u, 0x09000000u, 0x4a000000u, 0u);
	chacha_block(words, state);
	for (i = 0; i < 16; i++)
		store_le(bytes + i * 4, words[i]);
	print_hex(bytes, 64);

	putchar('\n');

	/* Section 2.4.2: encryption, counters 1 and 2, 128 bytes of keystream. */
	for (blk = 0; blk < 2; blk++) {
		init_state(state, (u32)(blk + 1), 0u, 0x4a000000u, 0u);
		chacha_block(words, state);
		off = blk * 64;
		for (i = 0; i < 16; i++)
			store_le(bytes + off + i * 4, words[i]);
	}

	plaintext = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
	for (i = 0; i < 114; i++)
		bytes[i] = (unsigned char)(bytes[i] ^ (unsigned char)plaintext[i]);
	print_hex(bytes, 114);
	return 0;
}
