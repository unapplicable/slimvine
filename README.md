<p align="center">
  <img src="assets/logo.png" width="220" alt="slimvine logo">
</p>

# slimvine

WebOS-ATL DRM provider plugins for LG webOS TVs. slimvine bridges the TV's
own DRM modules into Android Translation Layer's `MediaDrm`/`MediaCodec`
provider ABI, keeping ClearKey and clear playback independent.

Current target: LG 65SM9010PLA (webOS 4.5 / 4.10.2-31, firmware 05.50.00),
WebOS-ATL `v0.2.261` and later.

## Status

- **Widevine L1** works on the target TV with Media3: the webOS 4 Widevine
  CDM (interface v8, secure video path) is bridged into ATL with
  `WIDEVINE_MODULAR` + `svpVersion=30`. Newer wrapper interfaces 10/11 are
  supported by the same backend.
- **PlayReady** works with clear output on the target TV's v7 CDM adapter:
  licence acquisition and H.264/AAC decryption succeed, and video plays via
  the normal hardware decoder. PlayReady does not claim a secure pipeline
  because its secure metadata cannot carry the app-process decrypt context
  into `atlvdec`; see `docs/playready.md`.
- **ClearKey** remains a built-in ATL path and is unaffected by provider
  loading/failure.
- The former combined provider is split into two independent plugins:
  `slimvine-wv.so` (Widevine) and `slimvine-pr.so` (PlayReady), each with its
  own probe and manifest, sharing a common CDM runtime.

## Documentation

- `docs/provider.md` — provider ABI implementation, split plugin bundles,
  capabilities, deployment and session/renewal flow.
- `docs/widevine.md` — Widevine backend selection, secure pipeline and TV
  verification details.
- `docs/playready.md` — PlayReady v7 backend, licence flow, clear-output
  rationale and limitation.
- `docs/cdm-abi.md` — clean-room design of the webOS CDM interfaces, layouts
  and host behaviour implemented by slimvine.
- `docs/integration.md` — end-to-end WebOS-ATL/manager integration,
  deployment/verification context and testing notes.
- `docs/build.md` — build structure, container/CI workflow and legacy
  targets.
- `docs/tests.md` — test layers, stub CDM scenarios, and local/CI test
  commands.
- `docs/design.md` — overall WebOS-ATL/slimvine architecture.
- `docs/prototype.md` — historical JNI prototype.
- `docs/test-matrix.md` — TV sample results and known gaps.

## Build

```sh
sh native/build.sh            # armel plugins, probes, bundles and host tests -> work/native/
make -C native test           # host-native Catch2 tests only
```

Produces `slimvine-wv.so`, `slimvine-pr.so`, `slimvine-wv-probe`,
`slimvine-pr-probe`, and ready-to-install `slimvine-wv/` and `slimvine-pr/`
plugin directories. The build runs in a `debian:stretch-slim` container with
the armel softfp toolchain and glibc <= 2.24 symbols. GitHub Actions builds
and uploads the same plugin bundles (`.github/workflows/build.yml`).

Legacy prototype artifacts are kept for history:

```sh
sh native/build-jni.sh        # old JNI prototype libslimvine-jni.so
sh native/build-test.sh       # standalone armel wvtest
sh native/build-atlvdec.sh    # historical patched atlvdec helper
python3 scripts/build_api_impl.py  # old patched api-impl.jar
```
