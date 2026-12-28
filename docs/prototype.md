# Widevine L1 ATL prototype

## Result (2026-12-28)

The TV's own Widevine CDM (`/usr/lib/libwvcdm_shared.so`, Chromium CDM interface v8, `svpVersion=30`) is
now loaded inside a WebOS-ATL app process and used through Android's `MediaDrm` / `MediaCrypto` /
`MediaCodec` APIs.  AndroidX Media3 Demo App 1.11.2 on the LG 65SM9010PLA played the Widevine L1 test
stream `Widevine DASH (policy tests) / HW secure all (L1)`:

- CDM open: `svpVersion=30`; session license request 2048 bytes.
- Widevine proxy license accepted (1765/1777 bytes, 8 usable keys, key IDs `...30`..`...37`).
- MediaCodec video samples decrypted through the CDM and fed to atlvdec/Starfish with
  `option.drm = WIDEVINE_MODULAR` and `svpVersion = 30`.
- First video frame presented (`first frame presented (pts 0.040 s)`), audio decoded and fed through the
  video pipeline, playback continued across adaptive 320x142 -> 854x380 resolution switch.
- `Widevine DASH (MP4, H264) / HD (cenc)` works the same way.

## Components

- `native/src/cdm.cpp` / `cdm.h`: imported tvfrontend CDM host (webOS Widevine v8 ABI, session/license/decrypt).
- `native/src/slimvine_jni.cpp`: JNI bridge exposed to `android.media.SlimvineDrm`:
  open/close CDM, create session, take key request, update license, close session, decrypt sample.
- `java/src/android/media/MediaDrm.java`: adds a slimvine CDM handle for Widevine:
  reports L1 (`SECURITY_LEVEL_HW_SECURE_ALL`, `PROPERTY_SECURITY_LEVEL=L1`), routes `getKeyRequest` /
  `provideKeyResponse` / `closeSession` to the native bridge.
- `java/src/android/media/SlimvineDrm.java`: Java side of the native bridge; loads `/tmp/slimvine/libslimvine.so`.
- `java/src/android/media/SlimvineMediaCodec.java`: replaces `MediaCodec.queueSecureInputBuffer`; decrypts
  Widevine samples through `SlimvineDrm` (video output includes SVP metadata appended by the CDM), passes
  clear/audio output to ATL's decoder, preserves ATL ClearKey path.
- `scripts/build_api_impl.py`: compiles the Java classes, merges them into the ATL `api-impl.jar` by
  smali/baksmali, and replaces `MediaCodec.queueSecureInputBuffer` with a call to `SlimvineMediaCodec`.
  It also raises ATL's MediaCodec input buffer minimum to 2 MiB (Media3 adaptive switch needed > 34560 B).
- `native/atlvdec/sf.c`: adds Starfish Load `option.drm = {"type":"WIDEVINE_MODULAR"}` and
  `"svpVersion":30` when `SLIMVINE_WIDEVINE=1`.
- `native/build-jni.sh`, `native/build-atlvdec.sh`: armel softfp builds using Debian stretch g++/gcc.

## TV prototype deployment (current method)

The manager runtime is root-owned and cannot be modified. For the prototype, create a symlink farm at
`/tmp/slimv/atl` from the manager runtime, replacing only
`lib/java/dex/android_translation_layer/api-impl.jar` with the patched jar, and launch ATL through a
patched copy of `AppRun` whose `LP` puts `/tmp/slimv/atl/lib:/tmp/slimv/atl/lib/art` first. This makes
`dladdr(_JNI_CreateJavaVM)` resolve `dex_install_dir` to `/tmp/slimv/atl/lib/java/dex/android_translation_layer`,
so ART compiles and loads the patched jar while the boot image and root runtime stay untouched.

Wrapper `bin/run` is the patched armel `atlvdec`; wrapper `bin/run.sh` exports `SLIMVINE_WIDEVINE=1` to the
atlvdec helper and passes `SLIMVINE_LIB=/tmp/slimvine/libslimvine.so`, `SLIMVINE_WIDEVINE=1`,
`SLIMVINE_CDM_DIR=/tmp/slimvine-cdm` to the app, and invokes `/tmp/slimvine/AppRun`.
Media3 Demo App auto-plays the sample named in `/tmp/slimvine-sample` (`Group / Sample`).

## Known limitations

- webOS 4.x Widevine v8 CDM rejects `cbcs` (`kDecryptError`); cbcs DASH streams fail. CENC works.
- The prototype uses a TV `/tmp` symlink farm and a patched wrapper `run.sh`; a rootless production path
  would need manager integration (or a supported runtime overlay hook) rather than `/tmp` hacks.
- HDCP policy streams depend on TV HDCP state and license server response.
- ClearKey and clear streams should retain ATL behavior; retest before shipping.

## Concrete prototype deploy steps used on the TV

```sh
# 1. build host artifacts
native/build-jni.sh
native/build-atlvdec.sh
python3 scripts/build_api_impl.py

# 2. upload libs/jar/atlvdec to /tmp/slimvine on the TV
cd ~/dev/webos-atl
scripts/tv-ssh.sh 'mkdir -p /tmp/slimvine /tmp/slimvine-cdm; chmod 777 /tmp/slimvine-cdm'
scripts/tv-ssh.sh 'cat > /tmp/slimvine/libslimvine.so && chmod 755 /tmp/slimvine/libslimvine.so' < ~/dev/slimvine/work/native/libslimvine.so
scripts/tv-ssh.sh 'cat > /tmp/slimvine/api-impl.jar && chmod 644 /tmp/slimvine/api-impl.jar' < ~/dev/slimvine/work/api-impl-slimvine.jar

# 3. symlink farm runtime (/tmp/slimv/atl) with patched jar (one shell loop; links point at manager rt)
M=/media/developer/apps/usr/palm/applications/io.github.sarahahzub.webosatl
rm -rf /tmp/slimv; mkdir -p /tmp/slimv/atl; cd "$M/rt/atl"
find . -type d | while read d; do mkdir -p "/tmp/slimv/atl/$d"; done
find . -type f | while read f; do case "$f" in
  ./lib/java/dex/android_translation_layer/api-impl.jar) ;;
  *) ln -s "$M/rt/atl/${f#./}" "/tmp/slimv/atl/$f" ;; esac; done
find . -type l | while read f; do ln -s "$(readlink "$f")" "/tmp/slimv/atl/$f"; done
chmod -R a+rX /tmp/slimv
cp /tmp/slimvine/api-impl.jar /tmp/slimv/atl/lib/java/dex/android_translation_layer/api-impl.jar

# 4. copy manager rt/AppRun to /tmp/slimvine/AppRun with LP prefixed by /tmp/slimv/atl/lib:/tmp/slimv/atl/lib/art
# 5. wrapper bin/run is patched atlvdec; wrapper bin/run.sh launches /tmp/slimvine/AppRun with
#    SLIMVINE_LIB=/tmp/slimvine/libslimvine.so SLIMVINE_WIDEVINE=1 SLIMVINE_CDM_DIR=/tmp/slimvine-cdm
#    and starts atlvdec with SLIMVINE_WIDEVINE=1
printf '%s' 'Widevine DASH (policy tests) / HW secure all (L1)' > /tmp/slimvine-sample
```

Expected log lines in the app's `run/app.log`:
```
SLIMVINE: loaded native library /tmp/slimvine/libslimvine.so
SLIMVINE: Widevine CDM open, svpVersion=30
SLIMVINE: startSession cdm=... request=2048 bytes
SLIMVINE: cdm keys sid=... n=8 usable=1 [...]
SLIMVINE: license accepted for ..., usable=1
```
and in `run/vdec.log`: `Load {... "drm":{"type":"WIDEVINE_MODULAR"},"svpVersion":30, ...}` followed by
`first frame presented`.
