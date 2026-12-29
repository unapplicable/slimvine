package android.media;

import java.nio.ByteBuffer;

/** Legacy Widevine/ClearKey input handling for ATL's MediaCodec.queueSecureInputBuffer. */
final class SlimvineMediaCodec {
	private static boolean isAudio(String name) {
		return "aac".equals(name) || "mp3".equals(name) || "opus".equals(name) || "ac3".equals(name)
		    || "eac3".equals(name) || "dca".equals(name) || "truehd".equals(name) || "flac".equals(name)
		    || "vorbis".equals(name) || "mp2".equals(name) || "alac".equals(name) || "pcm_s16le".equals(name);
	}

	private static int cryptoSampleSize(MediaCodec.CryptoInfo info) {
		int n = 0;
		int subs = info.numSubSamples;
		for (int i = 0; i < subs; i++) {
			if (info.numBytesOfClearData != null && i < info.numBytesOfClearData.length)
				n += info.numBytesOfClearData[i];
			if (info.numBytesOfEncryptedData != null && i < info.numBytesOfEncryptedData.length)
				n += info.numBytesOfEncryptedData[i];
		}
		return n;
	}

	static void queueSecureInputBuffer(MediaCrypto crypto, MediaCodec codec, int index, int offset,
	                                   MediaCodec.CryptoInfo info, long presentationTimeUs, int flags) {
		int size = cryptoSampleSize(info);
		if (size <= 0 || (flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
			codec.queueInputBuffer(index, offset, Math.max(0, size), presentationTimeUs, flags);
			return;
		}
		if (crypto == null) {
			throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_SESSION_NOT_OPENED,
			                                     "ATL: encrypted input to " + codec.getName() + ", configured without a MediaCrypto");
		}
		ByteBuffer in = codec.getInputBuffer(index);
		if (in == null)
			throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_SESSION_NOT_OPENED,
			                                     "ATL: no input buffer " + index);
		if (size > in.capacity())
			throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_FRAME_TOO_LARGE,
			                                     "ATL: encrypted sample of " + size + " bytes in a buffer of " + in.capacity());
		byte[] sample = new byte[size];
		if (offset < 0 || offset + size > in.capacity())
			throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_FRAME_TOO_LARGE,
			                                     "ATL: encrypted sample of " + size + " bytes at " + offset + " in a buffer of " + in.capacity());
		int oldPos = in.position();
		in.position(offset);
		in.get(sample, 0, size);
		in.position(oldPos);

		if (MediaDrm.WIDEVINE_UUID.equals(crypto.scheme())) {
			MediaCodec.CryptoInfo.Pattern pat = info.getPattern();
			int crypt = pat != null ? pat.getEncryptBlocks() : 0;
			int skip = pat != null ? pat.getSkipBlocks() : 0;
			boolean video = !isAudio(codec.getName());
			byte[] out = SlimvineDrm.decrypt(crypto.session(), video, info.key, info.iv,
			                                 info.numBytesOfClearData, info.numBytesOfEncryptedData,
			                                 info.numSubSamples, crypt, skip, info.mode,
			                                 presentationTimeUs, sample);
			if (out == null) {
				String why = SlimvineDrm.lastError();
				System.err.println("SLIMVINE: decrypt failed: " + why);
				throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_NO_KEY,
				                                     "SLIMVINE: " + why);
			}
			if (out.length > in.capacity())
				throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_FRAME_TOO_LARGE,
				                                     "SLIMVINE: output " + out.length + " > buffer " + in.capacity());
			if (offset + out.length > in.capacity())
				throw new MediaCodec.CryptoException(MediaCodec.CryptoException.ERROR_FRAME_TOO_LARGE,
				                                     "SLIMVINE: output " + out.length + " at " + offset + " > buffer " + in.capacity());
			in.limit(in.capacity());
			in.position(offset);
			in.put(out, 0, out.length);
			in.position(oldPos);
			codec.queueInputBuffer(index, offset, out.length, presentationTimeUs, flags);
			return;
		}

		// ClearKey: the original ATL path, decrypted in software before reaching the decoder.
		if (info.mode != MediaCodec.CRYPTO_MODE_UNENCRYPTED && size > 0) {
			MediaCodec.CryptoInfo.Pattern pat = info.getPattern();
			int crypt = pat != null ? pat.getEncryptBlocks() : 0;
			int skip = pat != null ? pat.getSkipBlocks() : 0;
			try {
				AtlClearKey.decrypt(AtlClearKey.is(crypto.scheme()) ? crypto.session() : null,
				                    info.key, info.iv, info.mode, crypt, skip, info.numSubSamples,
				                    info.numBytesOfClearData, info.numBytesOfEncryptedData, sample, 0,
				                    codec.getName());
			} catch (AtlClearKey.Failure e) {
				System.err.println(e.getMessage());
				throw new MediaCodec.CryptoException(e.code, e.getMessage());
			}
			in.position(offset);
			in.put(sample, 0, size);
			in.position(oldPos);
		}
		codec.queueInputBuffer(index, offset, size, presentationTimeUs, flags);
	}
}
