# TV test matrix (2026-12-29, split/optimized update 2026-12-30)

LG 65SM9010PLA (webOS 4.10.2), WebOS-ATL `feature/drm-provider-cutout`.
Final verification (2026-12-29) used the rebuilt full ATL runtime
(`atl32-renewal2-52478906342.sqfs`: updated `libtranslation_layer_main.so` and
`api-impl.jar` with `MediaCodec.native_set_drm` and DRM renewal events), the
production `atlvdec` built from the branch, and the real slimvine provider
with no `ATLVDEC_TEST_DRM` injection. Most rows below were collected with the
combined provider plugin before the repository was split into
`slimvine-wv.so` and `slimvine-pr.so`; the split, size-optimized artifacts
were verified on the TV separately (see below). Each sample was started
through Media3 Demo 1.11.2 and checked for license acceptance, first frame
presented, and Starfish stats. Earlier rows below were collected with the
preceding test wrapper; the renewal/transition/ClearKey rows were re-verified
on the rebuilt runtime.

## Split, size-optimized plugins (2026-12-30)

`native/Makefile` was updated to `-O2 -ffunction-sections -fdata-sections
-fvisibility=hidden -Wl,--gc-sections -Wl,--exclude-libs,ALL`, reducing each
plugin from 1,047,556 bytes to 145,748 bytes while still exporting
`atl_drm_provider_get`. The two split plugin directories/probes were installed
under the manager's `run/drm/` with `active.conf` pointing at both, and
started through the stock manager launcher:

| Plugin | Sample | Result |
|---|---|---|
| `slimvine-wv.so` | `60fps DASH / HD (MP4, H264, Widevine cenc)` | `provider slimvine-wv` active, CDM session request 2035 bytes, license accepted (4 usable keys), first frame, 47 FRAMEREADY/10 s, 0 errors |
| `slimvine-wv.so` | `Widevine DASH (WebM, VP9) / HD (cenc, full-sample)` | `provider slimvine-wv` active, CDM session request 2048 bytes, license accepted (8 usable keys), first frame, 48 FRAMEREADY/10 s, 0 errors |
| `slimvine-pr.so` | `SmoothStreaming / Super speed (MP4, H264, PlayReady)` | `provider slimvine-pr` active, CDM session request 6634 bytes, license accepted, first frame, 48 FRAMEREADY/10 s, 0 playback errors |
| `slimvine-pr.so` | `SmoothStreaming / Tears of Steel (MP4, H264, PlayReady)` (temporary test-app sample using Microsoft's `tearsofsteel_4k.ism.smoothstreaming/manifest`) | `provider slimvine-pr` active, CDM session request 6610 bytes, license accepted, first frame, 48 FRAMEREADY/10 s, 0 playback errors |

Both split probes ran on the TV with rc=0 (`slimvine-wv`: `WIDEVINE_MODULAR/30`;
`slimvine-pr`: `PLAYREADY/30`). The temporary second PlayReady sample entry was
removed by restoring the original test-app APK after the test; `/tmp` sample
selection files were removed as well.

## Widevine / encryptions and codecs

| Sample | Result |
|---|---|
| MP4 H.264 HD / UHD (cenc) | High 1080p and 4K play; adaptive switches work |
| MP4 H.265 HD / UHD (cenc) | HEVC 1080p and 4K play |
| 60fps DASH H.264 HD / 4K (cenc) | Both play at 60 fps |
| MP4 H.264 HD / UHD (cbcs) | Rejected before playback as unplayable by this device; webOS 4 Widevine v8 does not support cbcs |
| WebM VP9 HD (cenc, full/sub-sample) | **Fixed and verified**: after the WebOS-ATL Vorbis Xiph-extradata fix (patch `1925-vorbis-xiph-extradata.patch` synthesizes `[0x02, lacing(id), 0, id, setup]` from `csd-0`/`csd-1`), both Clear DASH (VP9+Vorbis) and Widevine DASH (VP9+Vorbis) play: first frame presented, audio decodes, and Widevine reaches 47-48 FRAMEREADY/10 s with 0 errors |
| MP4 WebM-init AV1 SD (cenc, L1) | WebM init type fixed (`mime=video/webm` -> CDM `webm`); license accepted, but no AV1 decoder on this TV (`none playable`). LG 65SM9010PLA (2019 NanoCell, Alpha 7 Gen2, webOS 4.5) has no AV1 hardware decode (LG lists AV1 only from webOS 5.0 / 2020 UHD models); ATL ships `libdav1d` but intentionally does not advertise software AV1 |
| DASH AV1 HD (cenc, L3) | License accepted, no AV1 video decoder (`none playable`) |

## Containers / clear paths

| Sample | Result |
|---|---|
| Clear DASH MP4 H.264/H.265 HD/UHD | Play |
| Clear DASH WebM VP9 HD | Plays with the Vorbis extradata fix (VP9 + Vorbis, first frame presented, audio track plays) |
| HLS Apple FMP4 advanced / TS | Play |
| SmoothStreaming H.264 Clear | Plays |
| SmoothStreaming H.264 PlayReady | **Plays** via slimvine PlayReady CDM v7 backend: license accepted (1248 bytes), H.264 + AAC decrypted to clear output in-app (no SVP metadata because its `DRM_DECRYPT_CONTEXT` pointer cannot cross to the `atlvdec` process), hardware decoder plays 368x208 -> 1280x720 with 48 FRAMEREADY/10 s, 0 errors. Secure PlayReady SVP output remains a follow-up |

## Widevine policy tests

| Policy sample | Result |
|---|---|
| SW secure crypto (L3), SW secure decode, HW secure crypto, HW secure decode, HW secure all (L1) | License accepted and first frame presented for all five (provider always selects the SVP secure video path and reports L1) |
| 20s license with renewal | **Fixed and verified**: CDM type-1 renewal messages are delivered to Media3 via `MediaDrm.EVENT_KEY_REQUIRED`; Media3 calls `getKeyRequest(..., KEY_TYPE_STREAMING)`, the provider returns the stored CDM renewal message as `REQUEST_TYPE_RENEWAL`, and `provideKeyResponse` calls `UpdateSession`. Played continuously past 50 s with repeated 20 s renewals (144/147/148-byte requests, 277-byte responses, 6+ renewals), no decrypt failure, first frame and Starfish stats continuing |
| 30s license (fails at ~30 s) | Fails as expected at ~31 s with `CryptoException` (`cdm decrypt failed rc=2`) |
| HDCP none / 1.0 / 2.0 / 2.1 / 2.2 / no digital output | All license accepted and first frame presented; note Host::QueryOutputProtectionStatus reports internal panel + HDCP unconditionally, so real external HDMI HDCP enforcement was not exercised |

## Additional rebuilt-runtime verification (2026-12-29)

| Sample | Result |
|---|---|
| HW secure all (L1) | Passed on rebuilt runtime: `ATL_DRM: codec pipeline secure WIDEVINE_MODULAR svpVersion 30`, `native_set_drm` resolved in the full `libtranslation_layer_main.so`, Starfish `DRM=WIDEVINE_MODULAR/30`, first frame and 10 s stats (48 FRAMEREADY, 0 errors) |
| Secure -> Clear -> Secure (cenc), shortened MPD | Passed all three periods: secure 320x142 and 854x380 opened with `DRM=WIDEVINE_MODULAR/30`; clear 1280x570 and 1920x856 opened without DRM; secure 1920x856 reopened with `DRM=WIDEVINE_MODULAR/30`. No DRM error during the clear period, confirming `native_set_drm` is per-stream/per-codec and per-transition rather than an env injection |
| ClearKey Angel One DASH (ClearKey backend + new runtime) | Played on rebuilt runtime: ClearKey key request/license/decrypt for H.264 + Opus, hardware video decode and resolution switch to 320x240, first frame and Starfish stats (48 FRAMEREADY, 0 errors); ClearKey stays independent of the Widevine provider |
| Clear DASH H.264 HD on rebuilt runtime | Played with no DRM descriptor (`OPEN ... (protocol 2)`, no `DRM=`) |

The earlier `Secure -> Clear -> Secure` short run already showed the secure -> clear transition; the longer 48 s run additionally reached clear -> secure. The rebuilt-runtime tests used the production `atlvdec` and did not pass `ATLVDEC_TEST_DRM`.

## Known test blockers / follow-ups

- CPU-rendered startup (`ATL_GL=sw` / `run/gpu-off`) failed loading
  `libwvcdm_shared.so` with `libgmp.so.3: cannot enable executable stack as
  shared object requires: Invalid argument`; GPU startup loaded it. Fixed in
  the WebOS-ATL branch launcher by preloading `/usr/lib/libgmp.so.3` when
  `ATL_DRM_PROVIDER` is configured; verified with the test wrapper in CPU mode
  (provider active, license accepted). The full manager IPK was not redeployed
  for that CPU-mode test.
- ClearKey on TV: tested with Shaka Angel One ClearKey DASH (with a locally built Media3 demo sample). Key request/license/decrypt (H.264 video + Opus audio) and resolution switch worked after fixing `AtlMediaCodecCrypto` to trim CryptoInfo subsample sizes to the actual input-buffer limit (Media3 WebM counts the 4-byte supplemental sample-size prefix for encrypted Opus; the input buffer is 4 bytes shorter -> `BufferUnderflowException` at ~11 s). `runtime-build/tests/clearkey-test.sh` host tests still cover ClearKey units.
- The TV tests initially used the rebuilt runtime files through the `/tmp/slimv/atl` override overlay and a replaced test wrapper `bin/run`; the full manager IPK was then rebuilt from PR #1 (`v0.2.263`, runtime `atl32-vorbisfix-52504726342.sqfs`), installed on the TV, and verified without any overlay: manager plugin discovery wrote `run/drm/active.conf` with `ENV_ATL_DRM_PROVIDER=.../run/drm/slimvine/libslimvine.so` (the historical combined plugin path), and the stock manager launcher played Widevine L1, PlayReady clear-output, and Clear/Widevine VP9+Vorbis samples with 47-48 FRAMEREADY/10 s and no DRM errors. The repository now builds the split `slimvine-wv.so` / `slimvine-pr.so` plugins instead of the combined `libslimvine.so`; migration is documented in `docs/provider.md` and `docs/integration.md`.
- TV screensaver/standby and a TV reboot cleared `/tmp` during the final manager deployment; the installed manager and plugin under `/media/developer` survived and all final manager-launcher tests ran from the new manager runtime with no `/tmp` overlay.
