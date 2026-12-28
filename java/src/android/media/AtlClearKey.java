package android.media;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.UUID;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/* tv32: ClearKey, the one DRM system ATL can do itself. The app gets the keys in the clear (from its own server, or
 * built in) and hands them to MediaDrm; the samples are AES-CTR ("cenc") encrypted, and MediaCodec decrypts each one
 * in place before it goes to the decoder, so the TV's decoders (Mode A and B) see a clear stream. As Android's own
 * ClearKey plugin: the request is {"kids":[...],"type":"temporary"} built from the init data's key ids, the response
 * is a JSON Web Key set, the counter is the IV as one 128-bit number and runs on across a sample's subsamples, and
 * only AES-CTR without a pattern is done (Android's ClearKey has no cbcs either). Widevine and PlayReady stay
 * impossible: their keys never leave a CDM. Checked by runtime-build/tests/clearkey-test.sh. Uses nothing outside
 * java.*, so that test runs it on a plain JVM. */
final class AtlClearKey {
	static final UUID CLEARKEY = UUID.fromString("e2719d58-a985-b3c9-781a-b030af78d30e");
	/* the common PSSH system id: ExoPlayer below API 27 opens ClearKey under it (FrameworkMediaDrm.adjustUuid), and
	 * Android's ClearKey plugin answers to both */
	static final UUID COMMON_PSSH = UUID.fromString("1077efec-c0b2-4d02-ace3-3c1e52e2fb4b");

	/* MediaCodec.CryptoException's codes */
	static final int ERROR_NO_KEY = 1, ERROR_SESSION_NOT_OPENED = 5, ERROR_UNSUPPORTED_OPERATION = 6;

	static final class Failure extends Exception {
		final int code;

		Failure(int code, String message) {
			super(message);
			this.code = code;
		}
	}

	private static final class Session {
		final HashMap<String, AtlAes> keys = new HashMap<>();
		boolean warnedKid;
	}

	private static final HashMap<String, Session> sessions = new HashMap<>();
	private static final HashSet<String> announced = new HashSet<>();
	private static long statFrom, statSamples, statBytes, statNs;

	static boolean is(UUID uuid) {
		return CLEARKEY.equals(uuid) || COMMON_PSSH.equals(uuid);
	}

	static void open(byte[] sessionId) {
		synchronized (sessions) {
			sessions.put(hex(sessionId), new Session());
		}
	}

	static void close(byte[] sessionId) {
		synchronized (sessions) {
			sessions.remove(hex(sessionId));
		}
	}

	static void removeKeys(byte[] sessionId) {
		Session s = session(sessionId);
		if (s != null)
			synchronized (s) {
				s.keys.clear();
			}
	}

	private static Session session(byte[] sessionId) {
		synchronized (sessions) {
			return sessionId == null ? null : sessions.get(hex(sessionId));
		}
	}

	/* ---- the key request ---- */

	/* the key ids the init data names: "cenc" (and "video/mp4", "audio/mp4") is one or more PSSH boxes, of which
	 * version 1 boxes of ClearKey or the common system list key ids (a version 0 ClearKey box carries the "keyids"
	 * JSON); "webm" is the key id itself; "keyids" is {"kids":["base64url", ...]} */
	static List<byte[]> keyIds(byte[] init, String mimeType) {
		List<byte[]> kids = new ArrayList<>();
		if (init == null)
			return kids;
		if (mimeType != null && mimeType.endsWith("webm")) {
			if (init.length == 16)
				kids.add(init.clone());
			return kids;
		}
		if ("keyids".equals(mimeType)) {
			jsonKids(new String(init, StandardCharsets.UTF_8), kids);
			return kids;
		}
		for (int p = 0; p + 32 <= init.length;) {
			int size = be32(init, p);
			if (size < 32 || size > init.length - p || be32(init, p + 4) != 0x70737368 /* pssh */)
				break;
			int version = init[p + 8] & 0xff;
			UUID system = new UUID(be64(init, p + 12), be64(init, p + 20));
			if (version >= 1 && is(system)) {
				int n = be32(init, p + 28);
				for (int i = 0; i < n && p + 32 + 16 * (i + 1) <= p + size; i++)
					kids.add(java.util.Arrays.copyOfRange(init, p + 32 + 16 * i, p + 48 + 16 * i));
			} else if (version == 0 && CLEARKEY.equals(system) && size >= 32) {
				int n = be32(init, p + 28);
				if (n > 0 && n <= size - 32)
					jsonKids(new String(init, p + 32, n, StandardCharsets.UTF_8), kids);
			}
			p += size;
		}
		if (kids.isEmpty() && init.length == 16 && be32(init, 4) != 0x70737368)
			kids.add(init.clone()); /* a bare key id */
		return kids;
	}

	private static void jsonKids(String json, List<byte[]> kids) {
		Matcher m = Pattern.compile("\"kids\"\\s*:\\s*\\[([^\\]]*)\\]").matcher(json);
		if (!m.find())
			return;
		Matcher s = Pattern.compile("\"([^\"]*)\"").matcher(m.group(1));
		while (s.find()) {
			byte[] kid = base64(s.group(1));
			if (kid != null && kid.length == 16)
				kids.add(kid);
		}
	}

	/* the request Android's ClearKey plugin makes (W3C EME's format): key ids in base64url without padding */
	static byte[] keyRequest(byte[] init, String mimeType, int keyType) {
		List<byte[]> kids = keyIds(init, mimeType);
		StringBuilder json = new StringBuilder("{\"kids\":[");
		StringBuilder ids = new StringBuilder();
		for (int i = 0; i < kids.size(); i++) {
			json.append(i == 0 ? "\"" : ",\"").append(base64url(kids.get(i))).append('"');
			ids.append(i == 0 ? "" : ", ").append(hex(kids.get(i)));
		}
		json.append("],\"type\":\"").append(keyType == 2 /* KEY_TYPE_OFFLINE */ ? "persistent-license" : "temporary").append("\"}");
		System.err.println("ATL: DRM: ClearKey key request (" + mimeType + ", " + (init == null ? 0 : init.length)
				+ " bytes of init data): " + (kids.isEmpty() ? "the init data names no key id" : "key id " + ids)
				+ "; ATL decrypts ClearKey in software");
		return json.toString().getBytes(StandardCharsets.UTF_8);
	}

	/* ---- the key response ---- */

	/* a JSON Web Key set, {"keys":[{"kty":"oct","k":"...","kid":"..."}, ...]}: base64url as the standard says, or
	 * the standard alphabet ExoPlayer turns it into below API 27 (ClearKeyUtil.adjustResponseData), with or without
	 * padding. Returns the key ids it stored (hex). */
	static List<String> provide(byte[] sessionId, byte[] response) throws Failure {
		String json = response == null ? "" : new String(response, StandardCharsets.UTF_8);
		Session s = session(sessionId);
		if (s == null) {
			open(sessionId);
			s = session(sessionId);
		}
		List<String> stored = new ArrayList<>();
		Matcher obj = Pattern.compile("\\{[^{}]*\\}").matcher(json);
		while (obj.find()) {
			String o = obj.group();
			String k = field(o, "k"), kid = field(o, "kid"), kty = field(o, "kty");
			if (k == null || (kty != null && !"oct".equals(kty)))
				continue;
			byte[] key = base64(k);
			byte[] id = kid != null ? base64(kid) : new byte[0];
			if (key == null || id == null || (key.length != 16 && key.length != 24 && key.length != 32))
				continue;
			synchronized (s) {
				s.keys.put(hex(id), new AtlAes(key));
			}
			stored.add(hex(id));
		}
		if (stored.isEmpty())
			throw new Failure(ERROR_NO_KEY, "ATL: ClearKey: the license response has no usable key (" + json.length() + " characters)");
		System.err.println("ATL: DRM: ClearKey: " + stored.size() + (stored.size() == 1 ? " key" : " keys") + " for session "
				+ hex(sessionId) + ", key id " + String.join(", ", stored));
		return stored;
	}

	private static String field(String obj, String name) {
		Matcher m = Pattern.compile("\"" + name + "\"\\s*:\\s*\"([^\"]*)\"").matcher(obj);
		return m.find() ? m.group(1) : null;
	}

	static HashMap<String, String> keyStatus(byte[] sessionId) {
		HashMap<String, String> map = new HashMap<>();
		Session s = session(sessionId);
		if (s != null)
			synchronized (s) {
				for (String kid : s.keys.keySet())
					map.put(kid, "USABLE");
			}
		return map;
	}

	/* ---- decryption ---- */

	/* data[off, off + the subsamples' total) is decrypted in place: each subsample's clear bytes are skipped, its
	 * encrypted bytes are XORed with the key stream, which runs on from one subsample to the next. mode 0 is a
	 * clear sample. */
	static void decrypt(byte[] sessionId, byte[] kid, byte[] iv, int mode, int encryptBlocks, int skipBlocks,
	                    int numSubSamples, int[] clearBytes, int[] encryptedBytes, byte[] data, int off, String what) throws Failure {
		if (mode == 0)
			return;
		if (mode != 1)
			throw new Failure(ERROR_UNSUPPORTED_OPERATION, "ATL: ClearKey: " + what + " is AES-CBC (cbcs) encrypted; ClearKey is AES-CTR (cenc) only");
		if (encryptBlocks != 0 || skipBlocks != 0)
			throw new Failure(ERROR_UNSUPPORTED_OPERATION, "ATL: ClearKey: " + what + " uses pattern encryption (" + encryptBlocks + ":" + skipBlocks + "); ClearKey is plain AES-CTR only");
		long t0 = System.nanoTime();
		AtlAes aes = key(sessionId, kid);
		byte[] ctr = new byte[16];
		if (iv != null)
			System.arraycopy(iv, 0, ctr, 0, Math.min(16, iv.length));
		byte[] ks = new byte[16];
		int used = 16, p = off, total = 0;
		for (int i = 0; i < numSubSamples; i++) {
			p += clearBytes == null ? 0 : clearBytes[i];
			int n = encryptedBytes == null ? 0 : encryptedBytes[i];
			if (n < 0 || p + n > data.length)
				throw new Failure(ERROR_UNSUPPORTED_OPERATION, "ATL: ClearKey: " + what + ": subsample " + i + " runs past the buffer");
			total += n;
			int end = p + n;
			while (p < end && used < 16)
				data[p++] ^= ks[used++];
			while (end - p >= 16) {
				aes.encrypt(ctr, ks);
				next(ctr);
				for (int j = 0; j < 16; j++)
					data[p + j] ^= ks[j];
				p += 16;
			}
			if (p < end) {
				aes.encrypt(ctr, ks);
				next(ctr);
				used = 0;
				while (p < end)
					data[p++] ^= ks[used++];
			}
		}
		stats(what, kid, total, System.nanoTime() - t0);
	}

	/* the counter is the whole 16 bytes, big-endian, as OpenSSL's AES_ctr128_encrypt under Android's ClearKey */
	private static void next(byte[] ctr) {
		for (int i = 15; i >= 0; i--)
			if (++ctr[i] != 0)
				break;
	}

	private static AtlAes key(byte[] sessionId, byte[] kid) throws Failure {
		Session s = session(sessionId);
		if (s == null)
			throw new Failure(ERROR_SESSION_NOT_OPENED, "ATL: ClearKey: no open ClearKey session " + hex(sessionId)
					+ " (other DRM systems have no keys in ATL)");
		synchronized (s) {
			AtlAes aes = kid != null ? s.keys.get(hex(kid)) : null;
			if (aes == null && s.keys.size() == 1) {
				/* one key, and the samples name another id: the stream's default_KID and its license disagree;
				 * the one key is what the app gave */
				aes = s.keys.values().iterator().next();
				if (!s.warnedKid) {
					s.warnedKid = true;
					System.err.println("ATL: DRM: ClearKey: the samples name key id " + (kid == null ? "none" : hex(kid))
							+ ", the license only " + s.keys.keySet() + ": using that one");
				}
			}
			if (aes == null)
				throw new Failure(ERROR_NO_KEY, "ATL: ClearKey: no key for key id " + (kid == null ? "none" : hex(kid))
						+ " (the license gave " + s.keys.keySet() + ")");
			return aes;
		}
	}

	/* the first sample of each decoder, then every 30 s: how much was decrypted and what it cost */
	private static synchronized void stats(String what, byte[] kid, int bytes, long ns) {
		long now = System.nanoTime();
		if (announced.add(what)) {
			System.err.println("ATL: DRM: ClearKey: decrypting the " + what + " input in software (AES-CTR, key id "
					+ (kid == null ? "none" : hex(kid)) + ")");
			if (statFrom == 0)
				statFrom = now;
		}
		statSamples++;
		statBytes += bytes;
		statNs += ns;
		if (now - statFrom >= 30000000000L) {
			System.err.println(String.format(java.util.Locale.ROOT,
					"ATL: DRM: ClearKey: %d samples, %.1f MB decrypted in the last %.0f s: %.0f ms of work (%.1f %%)",
					statSamples, statBytes / 1048576.0, (now - statFrom) / 1e9, statNs / 1e6, 100.0 * statNs / (now - statFrom)));
			statFrom = now;
			statSamples = statBytes = statNs = 0;
		}
	}

	/* ---- encodings ---- */

	static String hex(byte[] b) {
		if (b == null)
			return "null";
		StringBuilder sb = new StringBuilder(b.length * 2);
		for (byte x : b)
			sb.append(Character.forDigit((x >> 4) & 15, 16)).append(Character.forDigit(x & 15, 16));
		return sb.toString();
	}

	static String base64url(byte[] b) {
		final String a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		StringBuilder sb = new StringBuilder();
		for (int i = 0; i < b.length; i += 3) {
			int n = (b[i] & 0xff) << 16 | (i + 1 < b.length ? (b[i + 1] & 0xff) << 8 : 0) | (i + 2 < b.length ? b[i + 2] & 0xff : 0);
			sb.append(a.charAt(n >> 18)).append(a.charAt((n >> 12) & 63));
			if (i + 1 < b.length)
				sb.append(a.charAt((n >> 6) & 63));
			if (i + 2 < b.length)
				sb.append(a.charAt(n & 63));
		}
		return sb.toString();
	}

	/* either alphabet, padding and white space ignored; null when it is not base64 */
	static byte[] base64(String s) {
		java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
		int acc = 0, bits = 0;
		for (int i = 0; i < s.length(); i++) {
			char c = s.charAt(i);
			int v;
			if (c >= 'A' && c <= 'Z')
				v = c - 'A';
			else if (c >= 'a' && c <= 'z')
				v = c - 'a' + 26;
			else if (c >= '0' && c <= '9')
				v = c - '0' + 52;
			else if (c == '+' || c == '-')
				v = 62;
			else if (c == '/' || c == '_')
				v = 63;
			else if (c == '=' || Character.isWhitespace(c) || c == '\\')
				continue; /* "\/" in JSON */
			else
				return null;
			acc = (acc << 6) | v;
			bits += 6;
			if (bits >= 8) {
				bits -= 8;
				out.write((acc >> bits) & 0xff);
			}
		}
		return out.toByteArray();
	}

	private static int be32(byte[] b, int o) {
		return ((b[o] & 0xff) << 24) | ((b[o + 1] & 0xff) << 16) | ((b[o + 2] & 0xff) << 8) | (b[o + 3] & 0xff);
	}

	private static long be64(byte[] b, int o) {
		return ((long)be32(b, o) << 32) | (be32(b, o + 4) & 0xffffffffL);
	}
}
