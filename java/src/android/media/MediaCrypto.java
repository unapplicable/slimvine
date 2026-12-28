package android.media;

import java.util.UUID;

/* tv32: the crypto half of a DRM session, given to MediaCodec.configure. A ClearKey session's samples are decrypted
 * by MediaCodec.queueSecureInputBuffer (AtlClearKey); other schemes have no keys in ATL, so their samples fail there.
 * It was an empty class: a player that made one for its decoder (ExoPlayer, for every protected stream) died with
 * NoSuchMethodError. */
public final class MediaCrypto {
	private final UUID uuid;
	private byte[] sessionId;

	public MediaCrypto(UUID uuid, byte[] sessionId) throws MediaCryptoException {
		if (uuid == null || sessionId == null)
			throw new MediaCryptoException("ATL: MediaCrypto needs a scheme and a session");
		this.uuid = uuid;
		this.sessionId = sessionId.clone();
	}

	public static boolean isCryptoSchemeSupported(UUID uuid) {
		return MediaDrm.isCryptoSchemeSupported(uuid);
	}

	/* no secure decoders in ATL: what can be decrypted is decrypted in software, and the decoders take it clear */
	public boolean requiresSecureDecoderComponent(String mime) {
		return false;
	}

	public synchronized void setMediaDrmSession(byte[] sessionId) throws MediaCryptoException {
		if (sessionId == null)
			throw new MediaCryptoException("ATL: MediaCrypto.setMediaDrmSession(null)");
		this.sessionId = sessionId.clone();
	}

	public void release() {
	}

	UUID scheme() {
		return uuid;
	}

	synchronized byte[] session() {
		return sessionId;
	}
}
