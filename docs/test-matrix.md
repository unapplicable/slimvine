# TV test matrix (2026-12-29)

LG 65SM9010PLA (webOS 4.10.2), WebOS-ATL `feature/drm-provider-cutout`
(`native_set_drm` still unavailable in the test runtime, so the test atlvdec was
started with `ATLVDEC_TEST_DRM=WIDEVINE_MODULAR:30`; the provider itself is the
real `libslimvine.so`). Each sample was started through Media3 Demo 1.11.2 and
checked for license acceptance, first frame presented, and Starfish stats.

## Widevine / encryptions and codecs

| Sample | Result |
|---|---|
| MP4 H.264 HD / UHD (cenc) | High 1080p and 4K play; adaptive switches work |
| MP4 H.265 HD / UHD (cenc) | HEVC 1080p and 4K play |
| 60fps DASH H.264 HD / 4K (cenc) | Both play at 60 fps |
| MP4 H.264 HD / UHD (cbcs) | Rejected before playback as unplayable by this device; webOS 4 Widevine v8 does not support cbcs |
| WebM VP9 HD (cenc, full/sub-sample) | **Video verified**: with a locally hosted audio-less VP9 MPD, both Clear and Widevine VP9 play on the TV's VP9 decoder/secure pipeline. The stock sample still fails because its Vorbis audio crashes ATL's `libavcodec` decoder (`Extradata corrupt`, SIGSEGV); this reproduces with Clear VP9 too and is unrelated to slimvine |
| MP4 WebM-init AV1 SD (cenc, L1) | WebM init type fixed (`mime=video/webm` -> CDM `webm`); license accepted, but no AV1 decoder on this TV (`none playable`). LG 65SM9010PLA (2019 NanoCell, Alpha 7 Gen2, webOS 4.5) has no AV1 hardware decode (LG lists AV1 only from webOS 5.0 / 2020 UHD models); ATL ships `libdav1d` but intentionally does not advertise software AV1 |
| DASH AV1 HD (cenc, L3) | License accepted, no AV1 video decoder (`none playable`) |

## Containers / clear paths

| Sample | Result |
|---|---|
| Clear DASH MP4 H.264/H.265 HD/UHD | Play |
| Clear DASH WebM VP9 HD | Blocked by the same ATL Vorbis audio crash as above; the audio-less VP9 MPD plays (see above) |
| HLS Apple FMP4 advanced / TS | Play |
| SmoothStreaming H.264 Clear | Plays |
| SmoothStreaming H.264 PlayReady | Fails cleanly with stub (`no CDM - key requests unsupported`); no PlayReady backend |

## Widevine policy tests

| Policy sample | Result |
|---|---|
| SW secure crypto (L3), SW secure decode, HW secure crypto, HW secure decode, HW secure all (L1) | License accepted and first frame presented for all five (provider always selects the SVP secure video path and reports L1) |
| 20s license with renewal | Plays ~20 s, then CDM emits renewal message type 1; provider stores it but there is no path to send it to the app/license server -> decrypt fails rc=2 around 21 s. Stock Android MediaDrm has `OnEventListener` / `EVENT_KEY_REQUIRED` and Media3 reacts by calling `getKeyRequest(..., KEY_TYPE_STREAMING)` again (returning `REQUEST_TYPE_RENEWAL`); the cut-out's `MediaDrm` setters are no-ops with wrong event constants and the provider ABI has no async event or renewal request path |
| 30s license (fails at ~30 s) | Fails as expected at ~31 s with `CryptoException` (`cdm decrypt failed rc=2`) |
| HDCP none / 1.0 / 2.0 / 2.1 / 2.2 / no digital output | All license accepted and first frame presented; note Host::QueryOutputProtectionStatus reports internal panel + HDCP unconditionally, so real external HDMI HDCP enforcement was not exercised |

## Known test blockers / follow-ups

- `native_set_drm` is missing in the current test runtime (`UnsatisfiedLinkError`
  is caught); production needs the rebuilt translation-layer native and no
  `ATLVDEC_TEST_DRM` injection.
- CPU-rendered startup (`ATL_GL=sw` / `run/gpu-off`) failed loading
  `libwvcdm_shared.so` with `libgmp.so.3: cannot enable executable stack as
  shared object requires: Invalid argument`; GPU startup loaded it. Fixed in
  the WebOS-ATL branch launcher by preloading `/usr/lib/libgmp.so.3` when
  `ATL_DRM_PROVIDER` is configured; verified with the test wrapper in CPU mode
  (provider active, license accepted). The manager runtime itself was not
  redeployed for this test.
- License renewal needs an async channel from the provider/MediaDrm to the app
  or a provider-side renewal mechanism.
- `Secure -> Clear -> Secure (cenc)` was only tested in its first encrypted
  period; clear->secure transitions were not reached in the short run.
- ClearKey on TV: tested with Shaka Angel One ClearKey DASH (with a locally built Media3 demo sample). Key request/license/decrypt (H.264 video + Opus audio) and resolution switch worked after fixing `AtlMediaCodecCrypto` to trim CryptoInfo subsample sizes to the actual input-buffer limit (Media3 WebM counts the 4-byte supplemental sample-size prefix for encrypted Opus; the input buffer is 4 bytes shorter -> `BufferUnderflowException` at ~11 s). `runtime-build/tests/clearkey-test.sh` host tests still cover ClearKey units.
- A locally shortened `Secure -> Clear -> Secure` MPD was prepared, but the current test runtime lacks `native_set_drm`, so the test atlvdec still injects WIDEVINE_MODULAR via env into every pipeline; clear-period transitions cannot be validated faithfully until the rebuilt translation-layer native is deployed.
