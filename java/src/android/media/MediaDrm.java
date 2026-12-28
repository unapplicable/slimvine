package android.media;

import android.os.Handler;
import android.os.PersistableBundle;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

/* ATL has no DRM plugin (no Widevine/ClearKey/PlayReady CDM), but the
 * 0502 stub threw UnsupportedSchemeException from the constructor, so every app that
 * touches MediaDrm at startup dies (ITVX, 174 Orbit TV, 164 Sweet TV, Apple TV).
 * This stub answers like a software-only (L3) Widevine device: the constructor succeeds,
 * getPropertyString(PROPERTY_SECURITY_LEVEL) returns "L3", sessions open, and property
 * queries return plausible values. Anything that needs a real CDM (key requests,
 * provisioning) throws MediaDrmException instead of dying with UnsatisfiedLinkError or
 * a null dereference, so the app survives and can play clear content / show its UI;
 * protected playback fails cleanly. A real CDM is out of scope for this stub.
 * tv32: except ClearKey, whose keys the app hands over in the clear: AtlClearKey keeps them and
 * MediaCodec decrypts the samples (AES-CTR) in software. */
public final class MediaDrm implements AutoCloseable {

	public static final String PROPERTY_VENDOR = "vendor";
	public static final String PROPERTY_VERSION = "version";
	public static final String PROPERTY_DESCRIPTION = "description";
	public static final String PROPERTY_ALGORITHMS = "algorithms";
	public static final String PROPERTY_SECURITY_LEVEL = "securityLevel";
	public static final String PROPERTY_SYSTEM_ID = "systemId";
	public static final String PROPERTY_DEVICE_UNIQUE_ID = "deviceUniqueId";

	public static final int EVENT_KEY_REQUIRED = 1;
	public static final int EVENT_KEY_EXPIRED = 2;
	public static final int EVENT_PROVISION_REQUIRED = 3;
	public static final int EVENT_SESSION_RECLAIMED = 4;
	public static final int EVENT_VENDOR_DEFINED = 5;

	public static final int KEY_TYPE_STREAMING = 1;
	public static final int KEY_TYPE_OFFLINE = 2;
	public static final int KEY_TYPE_RELEASE = 3;

	public static final int SECURITY_LEVEL_UNKNOWN = 0;
	public static final int SECURITY_LEVEL_SW_SECURE_CRYPTO = 1;
	public static final int SECURITY_LEVEL_SW_SECURE_DECODE = 2;
	public static final int SECURITY_LEVEL_HW_SECURE_CRYPTO = 3;
	public static final int SECURITY_LEVEL_HW_SECURE_DECODE = 4;
	public static final int SECURITY_LEVEL_HW_SECURE_ALL = 5;

	public static final int KEY_STATUS_USABLE = 0;
	public static final int KEY_STATUS_EXPIRED = 1;
	public static final int KEY_STATUS_OUTPUT_NOT_ALLOWED = 2;
	public static final int KEY_STATUS_STATUS_PENDING = 3;
	public static final int KEY_STATUS_INTERNAL_ERROR = 4;

	public static final UUID WIDEVINE_UUID =
			UUID.fromString("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
	public static final UUID CLEARKEY_UUID =
			UUID.fromString("e2719d58-a985-b3c9-781a-b030af78d30e");
	public static final UUID PLAYREADY_UUID =
			UUID.fromString("9a04f079-9840-4286-ab92-e65be0885f95");

	public static final class KeyRequest {
		public static final int REQUEST_TYPE_INITIAL = 0;
		public static final int REQUEST_TYPE_RENEWAL = 1;
		public static final int REQUEST_TYPE_RELEASE = 2;
		public static final int REQUEST_TYPE_NONE = 3;
		public static final int REQUEST_TYPE_UPDATE = 4;

		private final byte[] mData;
		private final String mDefaultUrl;
		private final int mRequestType;

		public KeyRequest(byte[] data, String defaultUrl) {
			this(data, defaultUrl, REQUEST_TYPE_INITIAL);
		}

		KeyRequest(byte[] data, String defaultUrl, int requestType) {
			mData = data;
			mDefaultUrl = defaultUrl;
			mRequestType = requestType;
		}

		/* API 23: ExoPlayer reads it from every request (FrameworkMediaDrm.getKeyRequest) */
		public int getRequestType() {
			return mRequestType;
		}

		public byte[] getData() {
			return mData;
		}

		public String getDefaultUrl() {
			return mDefaultUrl;
		}
	}

	public static final class ProvisionRequest {
		private final byte[] mData;
		private final String mDefaultUrl;

		public ProvisionRequest(byte[] data, String defaultUrl) {
			mData = data;
			mDefaultUrl = defaultUrl;
		}

		public byte[] getData() {
			return mData;
		}

		public String getDefaultUrl() {
			return mDefaultUrl;
		}
	}

	public static interface KeyStatus {
		byte[] getKeyId();
		int getStatusCode();
	}

	public static interface OnEventListener {
		void onEvent(MediaDrm md, byte[] sessionId, int event, int extra, byte[] data);
	}

	public static interface OnExpirationUpdateListener {
		void onExpirationUpdate(MediaDrm md, byte[] sessionId, long expirationTimeMs);
	}

	public static interface OnKeyStatusChangeListener {
		void onKeyStatusChange(MediaDrm md, byte[] sessionId,
				List<KeyStatus> keyStatus, boolean hasNewUsableKey);
	}

	public static interface OnSessionLostStateListener {
		void onSessionLostState(MediaDrm md, byte[] sessionId);
	}

	private static int sNextSessionId = 1;
	private long slimHandle;


	/* Fixed fake device-unique id (32 bytes); the stub has no real device identity. */
	private static final byte[] DEVICE_UNIQUE_ID = new byte[] {
		(byte) 0x41, (byte) 0x54, (byte) 0x4c, (byte) 0x2d, (byte) 0x4d, (byte) 0x65, (byte) 0x64, (byte) 0x69,
		(byte) 0x61, (byte) 0x44, (byte) 0x72, (byte) 0x6d, (byte) 0x2d, (byte) 0x73, (byte) 0x74, (byte) 0x75,
		(byte) 0x62, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00,
		(byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x00, (byte) 0x01
	};

	private final UUID mUuid;
	private int mOpenSessions = 0;

	/* tv32: ATL_DRM_STUB=0 (an app's settings) reports no DRM at all, as Android does on a device without a CDM:
	 * an app that picks a protected stream because MediaDrm answered, and then fails at the key request, takes
	 * its clear stream instead. The default stays the L3 stub: apps that check for DRM at start and then play
	 * clear content (ITVX, Apple TV) die without it. */
	static boolean noDrm() {
		return "0".equals(System.getenv("ATL_DRM_STUB"));
	}

	public MediaDrm(UUID uuid) throws UnsupportedSchemeException {
		/* Stub: accept every scheme (Widevine/ClearKey/PlayReady at least) so apps
		 * get past construction; there is no CDM behind it. */
		if (noDrm())
			throw new UnsupportedSchemeException("ATL: no DRM (ATL_DRM_STUB=0)");
		mUuid = uuid;
		if (WIDEVINE_UUID.equals(uuid)) {
			slimHandle = SlimvineDrm.create();
			if (slimHandle == 0)
				System.err.println("SLIMVINE: Widevine CDM init failed: " + SlimvineDrm.lastError());
		}
	}

	public static boolean isCryptoSchemeSupported(UUID uuid) {
		return !noDrm() && isKnownScheme(uuid);
	}

	public static boolean isCryptoSchemeSupported(UUID uuid, String mimeType) {
		return !noDrm() && isKnownScheme(uuid);
	}

	public static boolean isCryptoSchemeSupported(UUID uuid, String mimeType, int securityLevel) {
		return !noDrm() && isKnownScheme(uuid)
		    && securityLevel <= (WIDEVINE_UUID.equals(uuid) ? SECURITY_LEVEL_HW_SECURE_ALL : SECURITY_LEVEL_SW_SECURE_CRYPTO);
	}

	public static List<UUID> getSupportedCryptoSchemes() {
		List<UUID> schemes = new ArrayList<UUID>();
		if (noDrm())
			return schemes;
		schemes.add(WIDEVINE_UUID);
		schemes.add(CLEARKEY_UUID);
		return schemes;
	}

	public static int getMaxSecurityLevel() {
		return SECURITY_LEVEL_HW_SECURE_ALL;
	}

	public String getPropertyString(String propertyName) {
		if (WIDEVINE_UUID.equals(mUuid)) {
			if (PROPERTY_SECURITY_LEVEL.equals(propertyName)) return "L1";
			if (PROPERTY_VENDOR.equals(propertyName)) return "Google";
			if (PROPERTY_VERSION.equals(propertyName)) return "14.0.0";
			if (PROPERTY_DESCRIPTION.equals(propertyName)) return "SLIMVINE webOS Widevine (TV CDM)";
			if (PROPERTY_ALGORITHMS.equals(propertyName)) return "AESCTR";
			if (PROPERTY_SYSTEM_ID.equals(propertyName)) return "edef8ba979d64acea3c827dcd51d21ed";
			return "";
		}
		if (PROPERTY_SECURITY_LEVEL.equals(propertyName)) {
			return "L3";
		} else if (PROPERTY_VENDOR.equals(propertyName)) {
			return "Google";
		} else if (PROPERTY_VERSION.equals(propertyName)) {
			return "1.4";
		} else if (PROPERTY_DESCRIPTION.equals(propertyName)) {
			return "ATL MediaDrm stub (no CDM)";
		} else if (PROPERTY_ALGORITHMS.equals(propertyName)) {
			return "AESCTR";
		} else if (PROPERTY_SYSTEM_ID.equals(propertyName)) {
			return "00000000000000000000000000000000";
		}
		return "";
	}

	public byte[] getPropertyByteArray(String propertyName) {
		if (PROPERTY_DEVICE_UNIQUE_ID.equals(propertyName)) {
			return DEVICE_UNIQUE_ID.clone();
		}
		return new byte[0];
	}

	public void setPropertyString(String propertyName, String value) {
	}

	public void setPropertyByteArray(String propertyName, byte[] value) {
	}

	public byte[] openSession() throws MediaDrmException {
		return newSessionId();
	}

	public byte[] openSession(int securityLevel) throws MediaDrmException {
		return newSessionId();
	}

	public void closeSession(byte[] sessionId) {
		if (mOpenSessions > 0) {
			mOpenSessions--;
		}
		if (AtlClearKey.is(mUuid))
			AtlClearKey.close(sessionId);
		if (WIDEVINE_UUID.equals(mUuid))
			SlimvineDrm.closeSession(sessionId);
	}

	public KeyRequest getKeyRequest(byte[] scope, byte[] init, String mimeType,
			int keyType, HashMap<String, String> optionalParameters)
			throws MediaDrmException {
		if (WIDEVINE_UUID.equals(mUuid)) {
			if (slimHandle == 0)
				throw new MediaDrmException("SLIMVINE: Widevine CDM unavailable: " + SlimvineDrm.lastError());
			byte[] msg = SlimvineDrm.startSession(scope, slimHandle, init, keyType);
			if (msg == null)
				throw new MediaDrmException("SLIMVINE: key request failed: " + SlimvineDrm.lastError());
			return new KeyRequest(msg, "", KeyRequest.REQUEST_TYPE_INITIAL);
		}
		/* tv32: ClearKey is done in software (AtlClearKey); the request names the init data's key ids */
		if (AtlClearKey.is(mUuid))
			return new KeyRequest(AtlClearKey.keyRequest(init, mimeType, keyType), "", KeyRequest.REQUEST_TYPE_INITIAL);
		/* tv32: which DRM a stream wants, for the problem report: Widevine and PlayReady cannot be done (their CDM
		 * is the TV's own, for LG's apps) */
		System.err.println("ATL: DRM: key request for " + schemeName(mUuid) + " (" + mUuid + "), " + mimeType + ", "
				+ (init == null ? 0 : init.length) + " bytes of init data: no CDM, the stream cannot play");
		throw new MediaDrmException("ATL: no CDM - key requests unsupported");
	}

	public byte[] provideKeyResponse(byte[] scope, byte[] response)
			throws MediaDrmException {
		if (WIDEVINE_UUID.equals(mUuid)) {
			if (SlimvineDrm.updateSession(scope, response) != 0)
				throw new MediaDrmException("SLIMVINE: license failed: " + SlimvineDrm.lastError());
			return new byte[0];
		}
		if (AtlClearKey.is(mUuid)) {
			try {
				AtlClearKey.provide(scope, response);
			} catch (AtlClearKey.Failure e) {
				System.err.println(e.getMessage());
				throw new MediaDrmException(e.getMessage());
			}
			return new byte[0]; /* streaming keys: no key set id, as Android's ClearKey */
		}
		throw new MediaDrmException("ATL: no CDM - key responses unsupported");
	}

	public HashMap<String, String> queryKeyStatus(byte[] sessionId) {
		if (WIDEVINE_UUID.equals(mUuid)) {
			HashMap<String, String> m = new HashMap<>();
			m.put("LicenseDurationRemaining", "2147483647");
			m.put("PlaybackDurationRemaining", "2147483647");
			return m;
		}
		return AtlClearKey.keyStatus(sessionId);
	}

	public int getSecurityLevel(byte[] sessionId) {
		if (WIDEVINE_UUID.equals(mUuid)) return SECURITY_LEVEL_HW_SECURE_ALL;
		return SECURITY_LEVEL_SW_SECURE_CRYPTO;
	}

	public void removeKeys(byte[] sessionId) {
		if (AtlClearKey.is(mUuid))
			AtlClearKey.removeKeys(sessionId);
	}

	public void restoreKeys(byte[] sessionId, byte[] keySetId) {
	}

	public ProvisionRequest getProvisionRequest() throws MediaDrmException {
		throw new MediaDrmException("ATL: no CDM - provisioning unsupported");
	}

	public void provideProvisionResponse(byte[] response) throws MediaDrmException {
		throw new MediaDrmException("ATL: no CDM - provisioning unsupported");
	}

	public PersistableBundle getMetrics() {
		return new PersistableBundle();
	}

	public Map<String, String> getSessionInfo(byte[] sessionId) {
		return new HashMap<String, String>();
	}

	public void setOnEventListener(OnEventListener listener) {
	}

	public void setOnEventListener(OnEventListener listener, Handler handler) {
	}

	public void setOnExpirationUpdateListener(OnExpirationUpdateListener listener) {
	}

	public void setOnExpirationUpdateListener(OnExpirationUpdateListener listener,
			Handler handler) {
	}

	public void setOnKeyStatusChangeListener(OnKeyStatusChangeListener listener) {
	}

	public void setOnKeyStatusChangeListener(OnKeyStatusChangeListener listener,
			Handler handler) {
	}

	public void setOnSessionLostStateListener(OnSessionLostStateListener listener) {
	}

	public void setOnSessionLostStateListener(OnSessionLostStateListener listener,
			Handler handler) {
	}

	public boolean requiresSecureDecoder(String mime) {
		return false;
	}

	public boolean requiresSecureDecoder(String mime, int securityLevel) {
		return false;
	}

	public int getMaxSessionCount() {
		return 16;
	}

	public int getOpenSessionCount() {
		return mOpenSessions;
	}

	@Override
	public void close() {
		release();
	}

	public void release() {
		if (slimHandle != 0) {
			SlimvineDrm.destroy(slimHandle);
			slimHandle = 0;
		}
	}

	private static String schemeName(UUID uuid) {
		return WIDEVINE_UUID.equals(uuid) ? "Widevine" : AtlClearKey.is(uuid) ? "ClearKey"
			: PLAYREADY_UUID.equals(uuid) ? "PlayReady" : "an unknown scheme";
	}

	/* ClearKey also under the common PSSH id (ExoPlayer below API 27 asks for that one) */
	private static boolean isKnownScheme(UUID uuid) {
		return WIDEVINE_UUID.equals(uuid) || AtlClearKey.is(uuid)
				|| PLAYREADY_UUID.equals(uuid);
	}

	private synchronized byte[] newSessionId() {
		byte[] sessionId = new byte[16];
		int id;
		synchronized (MediaDrm.class) { /* the counter is shared: ClearKey keeps keys by session id */
			id = sNextSessionId++;
		}
		sessionId[12] = (byte) ((id >> 24) & 0xff);
		sessionId[13] = (byte) ((id >> 16) & 0xff);
		sessionId[14] = (byte) ((id >> 8) & 0xff);
		sessionId[15] = (byte) (id & 0xff);
		mOpenSessions++;
		if (AtlClearKey.is(mUuid))
			AtlClearKey.open(sessionId);
		return sessionId;
	}
}
