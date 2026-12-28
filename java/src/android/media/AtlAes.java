package android.media;

/* tv32: AES encryption (FIPS-197), 128/192/256-bit keys, table-driven: the block cipher under ClearKey's AES-CTR
 * (AtlClearKey). Its own, not javax.crypto: nothing here depends on which security providers the runtime registers,
 * and the bench test (runtime-build/tests/clearkey) checks it against FIPS-197 and Python's cryptography. Only
 * encryption: CTR decrypts with the cipher's encryption. */
final class AtlAes {
	private static final int[] S = new int[256];
	private static final int[] T0 = new int[256], T1 = new int[256], T2 = new int[256], T3 = new int[256];

	static {
		/* the S-box from the field's arithmetic: p runs over the multiplicative group (times 3), q is its inverse */
		int p = 1, q = 1;
		do {
			p = (p ^ (p << 1) ^ ((p & 0x80) != 0 ? 0x1b : 0)) & 0xff;
			q ^= q << 1;
			q ^= q << 2;
			q ^= q << 4;
			q &= 0xff;
			if ((q & 0x80) != 0)
				q ^= 0x09;
			int x = q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4);
			S[p] = (x ^ 0x63) & 0xff;
		} while (p != 1);
		S[0] = 0x63;
		for (int i = 0; i < 256; i++) {
			int s = S[i], s2 = xtime(s), s3 = s2 ^ s;
			int t = (s2 << 24) | (s << 16) | (s << 8) | s3;
			T0[i] = t;
			T1[i] = (t >>> 8) | (t << 24);
			T2[i] = (t >>> 16) | (t << 16);
			T3[i] = (t >>> 24) | (t << 8);
		}
	}

	private static int rotl8(int x, int n) {
		return ((x << n) | (x >>> (8 - n))) & 0xff;
	}

	private static int xtime(int a) {
		return ((a << 1) ^ ((a & 0x80) != 0 ? 0x1b : 0)) & 0xff;
	}

	private static int subWord(int w) {
		return (S[w >>> 24] << 24) | (S[(w >>> 16) & 0xff] << 16) | (S[(w >>> 8) & 0xff] << 8) | S[w & 0xff];
	}

	private final int[] rk;
	private final int rounds;

	AtlAes(byte[] key) {
		int nk = key.length / 4;
		if (key.length != 16 && key.length != 24 && key.length != 32)
			throw new IllegalArgumentException("AES key of " + key.length + " bytes");
		rounds = nk + 6;
		rk = new int[4 * (rounds + 1)];
		for (int i = 0; i < nk; i++)
			rk[i] = ((key[4 * i] & 0xff) << 24) | ((key[4 * i + 1] & 0xff) << 16) | ((key[4 * i + 2] & 0xff) << 8) | (key[4 * i + 3] & 0xff);
		int rcon = 1;
		for (int i = nk; i < rk.length; i++) {
			int t = rk[i - 1];
			if (i % nk == 0) {
				t = subWord((t << 8) | (t >>> 24)) ^ (rcon << 24);
				rcon = xtime(rcon);
			} else if (nk > 6 && i % nk == 4) {
				t = subWord(t);
			}
			rk[i] = rk[i - nk] ^ t;
		}
	}

	private static int word(byte[] b, int o) {
		return ((b[o] & 0xff) << 24) | ((b[o + 1] & 0xff) << 16) | ((b[o + 2] & 0xff) << 8) | (b[o + 3] & 0xff);
	}

	private static void put(byte[] b, int o, int w) {
		b[o] = (byte)(w >>> 24);
		b[o + 1] = (byte)(w >>> 16);
		b[o + 2] = (byte)(w >>> 8);
		b[o + 3] = (byte)w;
	}

	/* one 16-byte block: out = AES(in); in and out may be the same array */
	void encrypt(byte[] in, byte[] out) {
		int s0 = word(in, 0) ^ rk[0], s1 = word(in, 4) ^ rk[1], s2 = word(in, 8) ^ rk[2], s3 = word(in, 12) ^ rk[3];
		int k = 4;
		for (int r = 1; r < rounds; r++, k += 4) {
			int t0 = T0[s0 >>> 24] ^ T1[(s1 >>> 16) & 0xff] ^ T2[(s2 >>> 8) & 0xff] ^ T3[s3 & 0xff] ^ rk[k];
			int t1 = T0[s1 >>> 24] ^ T1[(s2 >>> 16) & 0xff] ^ T2[(s3 >>> 8) & 0xff] ^ T3[s0 & 0xff] ^ rk[k + 1];
			int t2 = T0[s2 >>> 24] ^ T1[(s3 >>> 16) & 0xff] ^ T2[(s0 >>> 8) & 0xff] ^ T3[s1 & 0xff] ^ rk[k + 2];
			int t3 = T0[s3 >>> 24] ^ T1[(s0 >>> 16) & 0xff] ^ T2[(s1 >>> 8) & 0xff] ^ T3[s2 & 0xff] ^ rk[k + 3];
			s0 = t0;
			s1 = t1;
			s2 = t2;
			s3 = t3;
		}
		put(out, 0, ((S[s0 >>> 24] << 24) | (S[(s1 >>> 16) & 0xff] << 16) | (S[(s2 >>> 8) & 0xff] << 8) | S[s3 & 0xff]) ^ rk[k]);
		put(out, 4, ((S[s1 >>> 24] << 24) | (S[(s2 >>> 16) & 0xff] << 16) | (S[(s3 >>> 8) & 0xff] << 8) | S[s0 & 0xff]) ^ rk[k + 1]);
		put(out, 8, ((S[s2 >>> 24] << 24) | (S[(s3 >>> 16) & 0xff] << 16) | (S[(s0 >>> 8) & 0xff] << 8) | S[s1 & 0xff]) ^ rk[k + 2]);
		put(out, 12, ((S[s3 >>> 24] << 24) | (S[(s0 >>> 16) & 0xff] << 16) | (S[(s1 >>> 8) & 0xff] << 8) | S[s2 & 0xff]) ^ rk[k + 3]);
	}
}
