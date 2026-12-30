# Widevine backend

`native/widevine/` builds the Widevine provider `slimvine-wv.so` and its
isolated probe `slimvine-wv-probe`. It uses the shared host runtime in
`native/common/` and exposes exactly one key system through the WebOS-ATL
provider ABI.

## Module selection

Widevine candidates, in order:

1. `/usr/lib/libwidevine-wrapper.so`, init symbol `InitializeCdmModule_10`,
   module interfaces 11 and 10. This is the newer wrapper found on later
   webOS versions.
2. `/usr/lib/libwvcdm_shared.so`, init symbol `InitializeCdmModule`,
   interface 8. This is the webOS 4 library.

The first readable candidate that has not been marked failed in this process
is selected. `CreateCdmInstance` is tried in descending order and the first
non-null instance is used. A v8 instance is checked against three library
symbols at vtable slots 8, 17 and 19 before it is called through the common
v11-shaped adapter. A mismatch refuses the instance and avoids an ABI-broken
call.

The backend reports `WIDEVINE_MODULAR` as its DRM type and marks video output
as `ATL_DRM_OUTPUT_SECURE_PIPELINE`. The decoder pipeline metadata version is
30 for the webOS 4 v8 library and 40 for interface 10/11 libraries.

## Capabilities

| Field | Value |
|---|---|
| Provider name | `slimvine-wv` |
| Key system | `com.widevine.alpha` |
| Android UUID | `edef8ba9-79d6-4ace-a3c8-27dcd51d21ed` |
| Security level | `L1`, max level 5 |
| DRM type | `WIDEVINE_MODULAR` |
| SVP version | 30 (v8), 40 (v10/v11) |
| Flags | `ATL_DRM_CAP_SECURE_PIPELINE` |
| Algorithms | `AESCTR` (CENC; cbcs is rejected) |
| Priority | 10 |

The provider always requests the secure video path for video samples on the
supported libraries. Effective security is still intersected by WebOS-ATL
with the TV decoder/`atlvdec` capability before apps see L1.

## Session and licence flow

- `create_instance` opens the TV module with `Initialize(false, false, true)`:
  no distinctive identifier, no persistent state, hardware-secure codecs.
- Init data type is `cenc` for ISO-BMFF/MP4 and `webm` for WebM mime types.
  `keyids` is supported by the runtime for other callers.
- `ATL_DRM_EVENT_KEY_REQUIRED` is delivered for CDM message type 1 (licence
  renewal) to the Android session that owns the CDM session ID. The stored
  renewal message is returned on the next `get_key_request_fn` call with
  `ATL_DRM_REQUEST_RENEWAL`, and the subsequent `provide_key_response_fn`
  calls `UpdateSession`.
- Initial creation resolves with a session ID; the webOS 4 wrapper's
  duplicate resolution without a session ID is handled by taking the ID from
  the message announced during creation.
- Clear lead-in samples of an encrypted stream use the first usable key ID of
  the stream.

## Secure-pipeline behaviour

- Video `Decrypt` passes `is_video=1` to v8 and leaves the sample encrypted
  with appended secure-pipeline metadata. `svpVersion=30` is reported for
  webOS 4 v8; the `atlvdec`/Starfish Load payload places it in
  `externalStreamingInfo`.
- Audio `Decrypt` passes `is_video=0`; v8 returns clear audio samples, which
  are queued to the decoder normally.
- The input record timestamp is fixed at zero for the secure path; the app
  and decoder pipeline track presentation time separately.
- AES-CBC/cbcs is rejected before calling the module. The webOS 4 v8 module
  has no cbcs path.

## TV verification context

The original combined provider binary was verified on the target TV
(LG 65SM9010PLA, webOS 4.10.2) through the WebOS-ATL manager plugin loader.
The verified Widevine samples were:

- Widevine DASH H.264 HD (cenc) and adaptive 320x142 -> 854x380 -> 1280x570
  -> 1920x856 playback, 48 FRAMEREADY/10 s, 0 errors.
- Widevine DASH VP9 + Vorbis after the Vorbis Xiph-extradata fix in WebOS-ATL
  (patch `1925-vorbis-xiph-extradata.patch`), 47 FRAMEREADY/10 s, 0 errors.
- 20 s licence renewal: repeated 20 s renewals past 50 s with updated
  `UpdateSession` responses and no decrypt failures.
- `Secure -> Clear -> Secure` transition: per-stream `native_set_drm` opened
  secure streams with `WIDEVINE_MODULAR/30` and clear streams without DRM.

The split, size-optimized `slimvine-wv.so` (145,748 bytes) and
`slimvine-wv-probe` artifacts were also verified on the TV through the stock
manager launcher with `active.conf` pointing at the split plugins:
`60fps DASH / HD (MP4, H264, Widevine cenc)` and
`Widevine DASH (WebM, VP9) / HD (cenc, full-sample)` both showed provider
`slimvine-wv`, licence accepted, first frame, 47-48 FRAMEREADY/10 s and 0
errors. See `docs/test-matrix.md`.
