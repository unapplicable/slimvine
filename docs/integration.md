# WebOS-ATL integration context

This document describes how the slimvine provider plugins fit into
WebOS-ATL and the verification/deployment context behind the repository. It
is the operational companion to `docs/provider.md`, `docs/widevine.md`,
`docs/playready.md` and `docs/cdm-abi.md`.

## End-to-end path

```
Android app / Media3
  -> WebOS-ATL API implementation (MediaDrm, MediaCrypto, MediaCodec)
  -> ATL DRM provider registry (one provider per Android UUID/session)
  -> dlopen(RTLD_LOCAL) provider plugin
       slimvine-wv.so  (Widevine)
       slimvine-pr.so  (PlayReady)
  -> common CDM runtime + backend
  -> TV CDM library (libwvcdm_shared.so / libwidevine-wrapper.so /
                     libplayreadycdmadapter.so)
  -> sample result:
       Widevine video: encrypted + SVP metadata -> atlvdec/Starfish
       Widevine audio / PlayReady video+audio: clear -> normal decoder
```

WebOS-ATL owns Android API semantics, built-in ClearKey, the `atl_drm_provider`
ABI header, provider loading/probing, capability intersection with decoder
capabilities, per-stream DRM descriptors (`native_set_drm`) and the manager.
slimvine owns the TV CDM access, CDM session/licence/decrypt logic, provider
capabilities and the isolated probes. No slimvine code patches
`api-impl.jar`, `atlvdec`, wrapper scripts or WebOS-ATL source files.

The ABI header `native/include/atl_drm_provider.h` is pinned from WebOS-ATL's
`native/drm/atl_drm_provider.h`. Provider errors stay in the fixed-size error
buffer and are converted to normal MediaDrm exceptions by ATL.

## Plugin discovery and launch

1. The WebOS-ATL manager scans its plugin roots, including the packaged
   `rt/drm/<name>` and writable sideload `run/drm/<name>` directories.
2. For each plugin directory it reads `manifest.json` (`name`, `arch`, `abi`,
   `entry`, `probe`, `priority`) and runs the probe binary against the entry
   shared object.
3. Probe success causes the manager to write
   `run/drm/active.conf` with `ENV_ATL_DRM_PROVIDER=<path>/<entry>` (multiple
   enabled plugins are colon-separated).
4. The app launcher exports the active provider path and per-app
   `ATL_DRM_STORAGE_DIR`. ATL loads each provider with `RTLD_LOCAL`, probes
   each UUID, intersects provider capabilities with `atlvdec`/decoder
   capabilities, and selects a backend for each `MediaDrm` instance.
5. On the target TV, CPU-mode startup needed `/usr/lib/libgmp.so.3`
   preloaded by the WebOS-ATL launcher for the Widevine library; GPU startup
   and the full manager IPK did not need the test wrapper overlay.

Current plugins are split into independent directories/manifests:

```
run/drm/slimvine-wv/{manifest.json,slimvine-wv.so,slimvine-wv-probe}
run/drm/slimvine-pr/{manifest.json,slimvine-pr.so,slimvine-pr-probe}
```

The old single `run/drm/slimvine/libslimvine.so` + `slimvine-probe` layout is
retired. When migrating an installed manager, disable/remove the old combined
plugin directory so the same UUIDs are not served by two providers.

## Widevine pipeline integration

- ATL receives a provider capability with `WIDEVINE_MODULAR` and
  `ATL_DRM_CAP_SECURE_PIPELINE`. On the target TV, `atlvdec` reports
  `"drm":{"securePipeline":true,"types":["WIDEVINE_MODULAR","PLAYREADY"],"svpVersion":30}`.
- The codec descriptor is passed per stream via `native_set_drm` and the
  helper opens the decoder with `drm.type = WIDEVINE_MODULAR` and
  `externalStreamingInfo.svpVersion = 30` (or 40 for newer interface).
  Putting `svpVersion` at the top level instead of under
  `externalStreamingInfo` stalled the secure pipeline after about 150 s in
  testing.
- `Secure -> Clear -> Secure` transitions use different descriptors per
  codec/period; clear periods open without DRM and do not inherit the DRM
  descriptor.
- Audio uses the clear path; Vorbis + VP9 playback required the WebOS-ATL
  Xiph extradata fix (standalone patch `1925-vorbis-xiph-extradata.patch`),
  which synthesizes `[0x02, lacing(csd-0), 0x00, csd-0, csd-1]` for
  `audio/vorbis`.

## PlayReady integration

`slimvine-pr.so` provides `PLAYREADY` with `ATL_DRM_OUTPUT_CLEAR` and no
secure-pipeline flag. PlayReady decrypts both audio and video in the app
process with `is_video=0`, returning clear H.264/AAC to ATL's normal hardware
decoder path. The secure PlayReady metadata contains an app-process
`DRM_DECRYPT_CONTEXT` pointer that the `atlvdec` PlayReady decryptor plugin
cannot clone across processes. See `docs/playready.md` for the limitation and
possible process-architecture solutions.

## Target TV and verification context

Target device for all TV verification: LG 65SM9010PLA, webOS 4.10.2-31
(firmware 05.50.00), with WebOS-ATL manager/plugin runtime and the Media3
Demo app. Specific LAN addresses, credentials, TV keys and licence secrets
are intentionally not stored in this repository.

The historical verification runtime used WebOS-ATL branch
`feature/drm-provider-cutout` (fork PR #1, DRM-provider cutout plus per-stream
`native_set_drm` and renewal events), the standalone Vorbis fix patch
`1925` (upstream WebOS-ATL PR #79 in review), and `atlvdec` built from the
branch. The manager was built as fork pre-release `v0.2.263`
(`io.github.sarahahzub.webosatl_0.2.263_arm.ipk`) with runtime image
`atl32-vorbisfix-52504726342.sqfs`; those artifacts were installed under the
manager's `run/` tree, plugins were discovered through `active.conf`, and
samples were played through the stock manager launcher without `/tmp`
overlays. The TV's `/media/developer` manager/plugin state survived a reboot;
`/tmp` test files were cleared.

Historical combined-binary TV results (2026-12-29) are recorded in
`docs/test-matrix.md`:

- Widevine L1 DASH H.264/H.265/VP9/Vorbis, adaptive switches, renewal past
  50 s, policy tests, and secure/clear transitions.
- PlayReady SmoothStreaming H.264 + AAC clear output with licence accepted,
  resolution switch, 48 FRAMEREADY/10 s and 0 errors.
- ClearKey DASH and clear MP4/WebM/HLS/SmoothStreaming playback, confirming
  ClearKey/clear paths remain independent of slimvine.

The split plugins are a refactor of the same provider logic into
`slimvine-wv.so` / `slimvine-pr.so` with separate probes and the common
backend runtime. Their armel stretch build is verified by the build script
and CI, and the size-optimized split plugins were verified on the TV on
2026-12-30 through the stock manager launcher: two Widevine videos (H.264
DASH and VP9 WebM DASH) and two PlayReady videos (SuperSpeedway and Tears of
Steel) played with license acceptance, first frame and 47-48 FRAMEREADY/10 s,
0 playback errors. See `docs/test-matrix.md` for the results.

## Testing notes

- Media3 Demo test wrapper (`bin/run.sh`) was used for local matrix runs to
  select samples and capture `app.log`, `vdec.log` and Starfish stats. The
  final manager verification restored the rendered manager launcher and did
  not use a `/tmp/slimv` overlay.
- Widevine provider logs are prefixed `SLIMVINE:` and CDM host logs `[cdm]`.
  Useful checks: provider active line, `startSession` request bytes, key list
  `usable=1`, `license accepted`, `decrypt#` debug lines when
  `SLIMVINE_DEBUG_DECRYPT=1`, and Starfish `FRAMEREADY`/error counts in
  `vdec.log`.
- `atlvdec` reports DRM capabilities in `hwcaps.json`; ATL intersects them
  with provider caps before reporting L1. A TV without the CDM library or
  with a failed probe must still launch and play clear/ClearKey content.
- Known gaps: real external HDMI HDCP enforcement (host reports internal
  panel + HDCP unconditionally), PlayReady secure SVP, CPU-mode libgmp
  preload dependency handled by the WebOS-ATL launcher, and historical
  WebOS-ATL manager host test fixture unrelated to slimvine.

## Repository hygiene

- The repository is public: no tokens, licence keys/shared secrets, local
  LAN addresses, TV keys or personal identifiers belong in code, docs or
  commit messages.
- Commit messages contain subject/body only, with no trailers or tools/agent
  attribution.
- Git tags are never moved or re-created for code changes; a new code change
  gets a new version/tag if one is needed.
