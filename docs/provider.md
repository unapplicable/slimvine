# slimvine WebOS-ATL provider

The provider implements WebOS-ATL's `atl_drm_provider.h` C ABI (`native/include/atl_drm_provider.h`,
copied from WebOS-ATL `native/drm/atl_drm_provider.h`). It replaces the earlier prototype's
patched-`MediaDrm` JNI approach.

## Files

- `native/src/slimvine_provider.cpp` — `atl_drm_provider_get()` and the provider operations
  (probe, create/destroy, session open/close, key request/response, key status, decrypt, free).
  Wraps the webOS CDM host in `cdm.cpp` for Widevine (UUID `edef8ba9-...`) and PlayReady (UUID
  `9a04f079-...`, via the TV's Chromium CDM v7 `libplayreadycdmadapter.so`).
- `native/src/slimvine_probe.c` — isolated probe executable used by the WebOS-ATL manager plugin
  loader; exits 0 only when the provider loads, implements the ABI and reports a usable Widevine CDM.
- `native/build-provider.sh` — builds armel softfp `libslimvine.so` (static libstdc++, glibc <= 2.24
  compatible) and `slimvine-probe`.

Capabilities reported for Widevine:

- provider `slimvine`, UUID `edef8ba9-79d6-4ace-a3c8-27dcd51d21ed`
- max security level `5` (`SECURITY_LEVEL_HW_SECURE_ALL`, `"L1"`)
- `drmType = WIDEVINE_MODULAR`, `svpVersion = 30` on webOS 4 Widevine v8
- flags `ATL_DRM_CAP_SECURE_PIPELINE`; videos return secure-pipeline samples (SVP metadata
  appended by the CDM), audio returns clear samples.
- PlayReady: UUID `9a04f079-9840-4286-ab92-e65be0885f95`, CDM interface v7 adapter, same
  `libslimvine.so`; reports `L1` but **no** secure-pipeline flag and returns clear video/audio
  samples (decrypted in the app through `PlayReadyKeySession`). PlayReady's SVP metadata embeds a
  `DRM_DECRYPT_CONTEXT` pointer valid only in the app process, so the TV pipeline's PlayReady
  decryptor plugin in `atlvdec` cannot clone it across processes; clear output plays through the
  normal hardware decoder instead.
- `ATL_DRM_STORAGE_DIR` (set per-app by the manager launcher) is used for CDM files; falls back
  to `SLIMVINE_CDM_DIR` or `/tmp/slimvine-cdm` for standalone tools.
- License renewal: CDM `OnSessionMessage` type 1 (renewal request) is delivered through the
  optional ABI-1 `set_event_callback_fn` as `ATL_DRM_EVENT_KEY_REQUIRED` (Android value 2)
  for the matching Android session. A subsequent `get_key_request_fn` on that existing
  session returns the stored CDM renewal message and reports `ATL_DRM_REQUEST_RENEWAL` via
  `last_key_request_type_fn`; `provide_key_response_fn` passes the response to
  `cdm_update_session` (`UpdateSession`). Repeated 20 s licence renewals were verified on the
  TV past 50 s of continuous Widevine L1 playback.

## Plugin bundle

For the manager to enable it, install under the manager's writable `run/drm/slimvine/`:

```
manifest.json:
  {"name":"slimvine","arch":"arm","abi":1,
   "entry":"libslimvine.so","probe":"slimvine-probe","priority":10}
libslimvine.so
slimvine-probe
```

The manager runs `slimvine-probe libslimvine.so` and writes `run/drm/active.conf` when it exits 0.
Apps then receive `ATL_DRM_PROVIDER=<path>/libslimvine.so`; ATL itself probes the provider again
and requires matching `atlvdec` DRM capabilities (`hwcaps.json` `drm` object) before advertising L1.

## TV verification (2026-12-29)

On the LG 65SM9010PLA with the WebOS-ATL `feature/drm-provider-cutout` runtime changes applied and
the Media3 Demo App:

- `slimvine-probe` on TV: `provider=slimvine level=L1 max=5 drm=WIDEVINE_MODULAR svp=30` (rc=0).
- `atlvdec` caps reported: `"drm":{"securePipeline":true,"types":["WIDEVINE_MODULAR","PLAYREADY"],"svpVersion":30}`.
- Media3 `Widevine DASH (policy tests) / HW secure all (L1)`:
  - `ATL: DRM: provider slimvine active for edef8ba9-... (L1, secure pipeline WIDEVINE_MODULAR/30)`
  - 2048-byte key request, Widevine test license accepted (1765 bytes), 8 usable keys.
  - Starfish Load contained `"drm":{"type":"WIDEVINE_MODULAR"}` and
    `option.externalStreamingInfo.svpVersion:30` (matching Kodi/tvfrontend; keeping `svpVersion` at
    `option` level let the secure pipeline stall after about 150 s) and `provider` set to the app id;
    it presented the first frame and played continuously past 5 minutes.
  - Audio feeds ran with 0 errors; adaptive 320x142 -> 854x380 -> 1280x570 -> 1920x856 switches
    worked without the earlier Media3 input-buffer error.
- Media3 `SmoothStreaming / Super speed (MP4, H264, PlayReady)`: the provider creates a CDM_7
  PlayReady session, fetches a 1248-byte licence from `playready.directtaps.net`, decrypts H.264 +
  AAC in the app to clear samples (PlayReady metadata is not sent through SVP), and the TV hardware
  decoder presents frames and resolution switches 368x208 -> 1280x720 with 48 FRAMEREADY/10 s.
- ClearKey software tests (`runtime-build/tests/clearkey-test.sh`) still pass on the WebOS-ATL branch.

See [`docs/test-matrix.md`](test-matrix.md) for the 2026-12-29 TV sample matrix and known gaps.
