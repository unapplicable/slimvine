package android.media;

import java.util.HashMap;

/** Native bridge to the TV's webOS Widevine CDM (Chromium CDM v8 on webOS 4.x). */
final class SlimvineDrm {
	// Bump if native/protocol changes.
	private static final HashMap<String, Session> sessions = new HashMap<>();
	private static boolean loaded;
	private static volatile String lastError = "";

	private static final class Session {
		final long handle;
		final String cdmSid;
		Session(long handle, String cdmSid) { this.handle = handle; this.cdmSid = cdmSid; }
	}

	static {
		try {
			String path = System.getenv("SLIMVINE_LIB");
			if (path == null || path.isEmpty())
				path = "/tmp/slimvine/libslimvine.so";
			System.load(path);
			loaded = true;
			System.err.println("SLIMVINE: loaded native library " + path);
		} catch (Throwable t) {
			loaded = false;
			lastError = "load native library: " + t;
			System.err.println("SLIMVINE: " + lastError);
		}
	}

	static boolean available() { return loaded; }
	static String lastError() { return lastError; }

	private static String key(byte[] sid) {
		if (sid == null) return "";
		StringBuilder b = new StringBuilder(sid.length * 2);
		for (byte x : sid) {
			b.append(Character.forDigit((x >> 4) & 0xf, 16));
			b.append(Character.forDigit(x & 0xf, 16));
		}
		return b.toString();
	}

	static long create() {
		if (!loaded) return 0;
		try {
			long h = nativeCreate();
			if (h == 0) lastError = "nativeCreate failed";
			return h;
		} catch (Throwable t) {
			lastError = "nativeCreate: " + t;
			System.err.println("SLIMVINE: " + lastError);
			return 0;
		}
	}

	static synchronized void destroy(long handle) {
		if (handle == 0) return;
		try {
			java.util.ArrayList<String> drop = new java.util.ArrayList<>();
			for (java.util.Map.Entry<String, Session> e : sessions.entrySet())
				if (e.getValue().handle == handle) drop.add(e.getKey());
			for (String k : drop) sessions.remove(k);
			if (loaded) nativeDestroy(handle);
		} catch (Throwable t) {
			System.err.println("SLIMVINE: destroy: " + t);
		}
	}

	static synchronized byte[] startSession(byte[] androidSid, long handle, byte[] init, int keyType) {
		if (!loaded || handle == 0) {
			lastError = "Widevine CDM not available";
			return null;
		}
		try {
			String cdmSid = nativeStartSession(handle, init, keyType);
			if (cdmSid == null) {
				lastError = nativeLastError(handle);
				return null;
			}
			sessions.put(key(androidSid), new Session(handle, cdmSid));
			byte[] msg = nativeTakeMessage(handle);
			if (msg == null) {
				lastError = "CDM produced no key request";
				return null;
			}
			System.err.println("SLIMVINE: startSession cdm=" + cdmSid + " request=" + msg.length + " bytes");
			return msg;
		} catch (Throwable t) {
			lastError = "startSession: " + t;
			System.err.println("SLIMVINE: " + lastError);
			return null;
		}
	}

	static synchronized int updateSession(byte[] androidSid, byte[] response) {
		Session s = sessions.get(key(androidSid));
		if (s == null) {
			lastError = "unknown session";
			return -1;
		}
		if (!loaded) {
			lastError = "Widevine CDM not available";
			return -1;
		}
		try {
			int rc = nativeUpdateSession(s.handle, s.cdmSid, response);
			if (rc != 0) lastError = nativeLastError(s.handle);
			return rc;
		} catch (Throwable t) {
			lastError = "updateSession: " + t;
			System.err.println("SLIMVINE: " + lastError);
			return -1;
		}
	}

	static synchronized void closeSession(byte[] androidSid) {
		Session s = sessions.remove(key(androidSid));
		if (s == null || !loaded) return;
		try {
			nativeCloseSession(s.handle, s.cdmSid);
		} catch (Throwable t) {
			System.err.println("SLIMVINE: closeSession: " + t);
		}
	}

	static synchronized byte[] decrypt(byte[] androidSid, boolean video, byte[] key, byte[] iv,
	                                   int[] clear, int[] enc, int nsubs, int crypt, int skip,
	                                   int mode, long ptsUs, byte[] data) {
		Session s = sessions.get(key(androidSid));
		if (s == null) {
			lastError = "unknown session";
			return null;
		}
		if (!loaded) {
			lastError = "Widevine CDM not available";
			return null;
		}
		try {
			byte[] out = nativeDecrypt(s.handle, s.cdmSid, video, key, iv, clear, enc, nsubs, crypt,
			                           skip, mode, ptsUs, data);
			if (out == null) lastError = nativeLastError(s.handle);
			return out;
		} catch (Throwable t) {
			lastError = "decrypt: " + t;
			System.err.println("SLIMVINE: " + lastError);
			return null;
		}
	}

	private static native long nativeCreate();
	private static native void nativeDestroy(long h);
	private static native String nativeStartSession(long h, byte[] init, int keyType);
	private static native byte[] nativeTakeMessage(long h);
	private static native int nativeUpdateSession(long h, String cdmSid, byte[] response);
	private static native void nativeCloseSession(long h, String cdmSid);
	private static native String nativeLastError(long h);
	private static native byte[] nativeDecrypt(long h, String cdmSid, boolean video, byte[] key, byte[] iv,
	                                           int[] clear, int[] enc, int nsubs, int crypt, int skip,
	                                           int mode, long ptsUs, byte[] data);
}
