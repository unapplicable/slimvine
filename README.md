<p align="center">
  <img src="assets/logo.png" width="220" alt="slimvine logo">
</p>

# slimvine

Research and implementation project for Widevine L1 support in Android Translation Layer (ATL) WebOS apps on LG webOS TV.

Target TV: LG 65SM9010PLA (webOS 4.5 / 4.10.2-31, firmware 05.50.00), WebOS-ATL v0.2.261.

## Status

Widevine L1 playback prototype works on the target TV with AndroidX Media3 Demo App: the TV's webOS 4
Widevine CDM (Chromium CDM v8, secure video path) is bridged into ATL's `MediaDrm`/`MediaCodec` and
samples are fed through `atlvdec`/Starfish with `WIDEVINE_MODULAR` + `svpVersion=30`.

- `docs/design.md` — integration design between WebOS-ATL and slimvine: Java/native cut-out layers,
  provider ABI, multi-backend selection, ClearKey coexistence, cross-TV safety and packaging.
- `docs/prototype.md` — prototype architecture, TV deployment steps, expected logs and known limitations.

## Build

```sh
native/build-jni.sh          # armel libslimvine.so
native/build-atlvdec.sh      # patched armel atlvdec
python3 scripts/build_api_impl.py  # patched api-impl.jar
```
