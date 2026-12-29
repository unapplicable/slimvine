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
| WebM VP9 HD / UHD (cenc, full/sub-sample) | Blocked by pre-existing ATL `libavcodec` Vorbis audio crash (`Extradata corrupt`, SIGSEGV), also on the Clear VP9 sample; Widevine video itself not reached |
| MP4 WebM-init AV1 SD (cenc, L1) | WebM init type fixed (`mime=video/webm` -> CDM `webm`); license accepted, but no AV1 decoder on this TV (`none playable`) |
| DASH AV1 HD (cenc, L3) | License accepted, no AV1 video decoder (`none playable`) |

## Containers / clear paths

| Sample | Result |
|---|---|
| Clear DASH MP4 H.264/H.265 HD/UHD | Play |
| Clear DASH WebM VP9 HD | Blocked by the same ATL Vorbis audio crash as above |
| HLS Apple FMP4 advanced / TS | Play |
| SmoothStreaming H.264 Clear | Plays |
| SmoothStreaming H.264 PlayReady | Fails cleanly with stub (`no CDM - key requests unsupported`); no PlayReady backend |

## Widevine policy tests

| Policy sample | Result |
|---|---|
| SW secure crypto (L3), SW secure decode, HW secure crypto, HW secure decode, HW secure all (L1) | License accepted and first frame presented for all five (provider always selects the SVP secure video path and reports L1) |
| 20s license with renewal | Plays ~20 s, then CDM emits renewal message type 1; provider stores it but there is no path to send it to the app/license server -> decrypt fails rc=2 around 21 s |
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
- No ClearKey sample exists in Media3 Demo; ClearKey remains covered by
  `runtime-build/tests/clearkey-test.sh` (host JVM), not this TV matrix.
