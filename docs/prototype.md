# Historical JNI prototype

This page records the first Widevine L1 prototype before the WebOS-ATL
provider ABI cut-out. The production integration now uses the split
`slimvine-wv.so` / `slimvine-pr.so` provider plugins described in
`docs/provider.md`; the files under `java/`, `native/legacy/` and the legacy
`atlvdec` test helper remain for history and standalone experiments.

## Result (2026-12-28)

The TV's own Widevine CDM (`/usr/lib/libwvcdm_shared.so`, interface v8,
`svpVersion=30`) was loaded inside an ATL app process and used through
Android's `MediaDrm` / `MediaCrypto` / `MediaCodec`. Media3 Demo App 1.11.2 on
the LG 65SM9010PLA played the Widevine L1 test stream:

- CDM open: `svpVersion=30`; session licence request 2048 bytes.
- Widevine proxy licence accepted (1765/1777 bytes, 8 usable keys).
- MediaCodec video samples decrypted through the CDM and fed to
  `atlvdec`/Starfish with `option.drm = WIDEVINE_MODULAR` and
  `svpVersion = 30`.
- First video frame presented, audio decoded, playback continued across an
  adaptive 320x142 -> 854x380 resolution switch.
- `Widevine DASH (MP4, H264) / HD (cenc)` worked the same way.

## Prototype components

- `native/common/` + `native/widevine/`: current clean-room CDM runtime and
  Widevine backend, also used by the split provider plugin.
- `native/legacy/slimvine_jni.cpp`: JNI bridge exposed to
  `android.media.SlimvineDrm`: open/close CDM, create session, take key
  request, update licence, close session, decrypt sample.
- `java/src/android/media/MediaDrm.java`: prototype `MediaDrm` overlay with a
  slimvine CDM handle for Widevine (reports L1, routes key request/response
  and close session).
- `java/src/android/media/SlimvineDrm.java`: Java side of the JNI bridge;
  loads `SLIMVINE_LIB` or `/tmp/slimvine/libslimvine-jni.so`.
- `java/src/android/media/SlimvineMediaCodec.java`: decrypts Widevine samples
  through `SlimvineDrm` and preserves ATL's ClearKey path.
- `scripts/build_api_impl.py`: compiles the Java overlay, merges it into an
  installed ATL `api-impl.jar` via smali/baksmali and patches
  `MediaCodec.queueSecureInputBuffer` plus input buffer slack.
- `native/atlvdec/sf.c`: test helper adding Starfish Load `option.drm` and
  `svpVersion` when `SLIMVINE_WIDEVINE=1` is set.
- Build wrappers: `native/build-jni.sh`, `native/build-atlvdec.sh`,
  `native/build-test.sh` (see `docs/build.md`).

## Prototype deployment method (historical)

The full manager runtime is root-owned and cannot be modified directly. For
the prototype a symlink farm at `/tmp/slimv/atl` was created from the manager
runtime, replacing only the `api-impl.jar` with the patched jar, and ATL was
launched through a patched copy of `AppRun` whose `LP` put
`/tmp/slimv/atl/lib:/tmp/slimv/atl/lib/art` first. This made
`dladdr(_JNI_CreateJavaVM)` resolve the dex install directory to the patched
jar while boot image and root runtime stayed untouched.

Wrapper `bin/run` was the patched armel `atlvdec`; wrapper `bin/run.sh`
exported `SLIMVINE_WIDEVINE=1` to the helper and passed
`SLIMVINE_LIB=/tmp/slimvine/libslimvine-jni.so`, `SLIMVINE_WIDEVINE=1`,
`SLIMVINE_CDM_DIR=/tmp/slimvine-cdm` to the app, then invoked
`/tmp/slimvine/AppRun`. Media3 Demo App auto-played the sample named in
`/tmp/slimvine-sample`.

## Known prototype limitations

- webOS 4.x Widevine v8 rejects cbcs; only CENC works.
- The `/tmp` symlink farm and patched wrapper were development scaffolding;
  the production path is the manager-managed provider plugin.
- HDCP policy streams depend on TV HDCP state and licence server response.
- PlayReady was added later in the native backend; secure PlayReady output
  remains blocked by the cross-process decrypt-context issue documented in
  `docs/playready.md`.

## Historical deployment steps

```sh
# 1. build host artifacts
sh native/build-jni.sh
sh native/build-atlvdec.sh
python3 scripts/build_api_impl.py

# 2. upload libs/jar/atlvdec to /tmp/slimvine on the TV
cd ~/dev/webos-atl
scripts/tv-ssh.sh 'mkdir -p /tmp/slimvine /tmp/slimvine-cdm; chmod 777 /tmp/slimvine-cdm'
scripts/tv-ssh.sh 'cat > /tmp/slimvine/libslimvine-jni.so && chmod 755 /tmp/slimvine/libslimvine-jni.so' < ~/dev/slimvine/work/native/libslimvine-jni.so
scripts/tv-ssh.sh 'cat > /tmp/slimvine/api-impl.jar && chmod 644 /tmp/slimvine/api-impl.jar' < ~/dev/slimvine/work/api-impl-slimvine.jar

# 3. symlink farm runtime (/tmp/slimv/atl) with patched jar
# 4. copy manager AppRun to /tmp/slimvine/AppRun with patched LP
# 5. wrapper bin/run is patched atlvdec; bin/run.sh launches the app with
#    SLIMVINE_LIB=/tmp/slimvine/libslimvine-jni.so SLIMVINE_WIDEVINE=1
printf '%s' 'Widevine DASH (policy tests) / HW secure all (L1)' > /tmp/slimvine-sample
```

Expected log lines in the app's `run/app.log`:

```
SLIMVINE: loaded native library /tmp/slimvine/libslimvine-jni.so
SLIMVINE: Widevine CDM open, svpVersion=30
SLIMVINE: startSession cdm=... request=2048 bytes
SLIMVINE: cdm keys sid=... n=8 usable=1
SLIMVINE: license accepted for ..., usable=1
```

and in `run/vdec.log`: a Starfish Load containing
`"drm":{"type":"WIDEVINE_MODULAR"},"svpVersion":30`, followed by
`first frame presented`.
