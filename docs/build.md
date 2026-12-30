# Build

The native build is organized around one cross Makefile and one container
wrapper. The output is armel softfp (`-march=armv7-a -mfpu=neon
-mfloat-abi=softfp -mthumb`) with static libstdc++/libgcc and glibc symbol
versions compatible with webOS 4's glibc 2.24.

## Files

- `native/Makefile` — all native targets and flags.
- `native/build.sh` — runs the build in `debian:stretch-slim` via
  `nerdctl` or `docker`; installs the armel cross compiler/make inside the
  container from Debian archive sources when missing.
- `native/scripts/build-in-container.sh` — in-container setup and `make`
  invocation.
- `native/scripts/verify-artifacts.sh` — checks that the two plugin entry
  points are exported and that no GLIBC symbol newer than 2.24 is required.
- `native/tests/` and `native/tests/stubs/` — Catch2 host-native unit and
  integration tests plus the stub CDM shared library; see `docs/tests.md`.
- `.github/workflows/build.yml` — GitHub Actions workflow that runs host
  tests, builds and uploads the split plugin bundles, and publishes the
  release snapshot.

## Quick build

From the repository root:

```sh
sh native/build.sh                 # -> work/native/
sh native/build.sh /path/to/out    # custom output directory
```

The wrapper detects `nerdctl` or `docker` (override with
`CONTAINER_ENGINE=...`) and uses passwordless `sudo` when the engine needs
it. It mounts `native/` and `tests/` read-only and the output directory
writable at `/out`. By default it runs Make target `everything`, which
builds the armel artifacts and runs the host-native Catch2 tests inside the
same container. Pass target `all` to build armel artifacts only.

## Artifacts

`sh native/build.sh /path/to/out all` runs Make target `all`, which produces:

```
<OUT>/slimvine-wv.so
<OUT>/slimvine-pr.so
<OUT>/slimvine-wv-probe
<OUT>/slimvine-pr-probe
<OUT>/slimvine-wv/manifest.json
<OUT>/slimvine-wv/slimvine-wv.so
<OUT>/slimvine-wv/slimvine-wv-probe
<OUT>/slimvine-pr/manifest.json
<OUT>/slimvine-pr/slimvine-pr.so
<OUT>/slimvine-pr/slimvine-pr-probe
```

The `slimvine-wv/` and `slimvine-pr/` directories are the deployable plugin
bundles for the WebOS-ATL manager. `verify` runs after the plugins and probes
are linked. The Makefile also has individual targets:

```sh
make -C native OUT=/out plugins
make -C native OUT=/out probes
make -C native OUT=/out bundles
make -C native OUT=/out verify
```

## Build model

- `common/log.c`, `common/cdm_library.cpp`, `common/cdm_runtime.cpp` and
  `common/provider_core.cpp` compile once into shared object files.
- `widevine/widevine_backend.cpp` is linked with the common objects to make
  `slimvine-wv.so`.
- `playready/playready_backend.cpp` is linked with the common objects to make
  `slimvine-pr.so`.
- `common/probe.c` is compiled twice with different
  `SLIMVINE_PROBE_UUID`/`SLIMVINE_PROBE_NAME` macros to make the two probe
  binaries. Each probe binary checks only its own UUID.
- Plugin links use `-shared -Wl,--no-undefined -Wl,--gc-sections
  -Wl,--exclude-libs,ALL -static-libstdc++ -static-libgcc`.
- Compilation uses `-O2 -ffunction-sections -fdata-sections -fvisibility=hidden`
  so only `atl_drm_provider_get` (plus linker plumbing) is exported and
  unreferenced static-library sections are dropped. This keeps each plugin at
  about 146 KB stripped instead of ~1 MB; no debug symbols are present.

Manual cross compilation outside a container is also supported if the
armel toolchain is on `PATH`:

```sh
make -C native OUT=/tmp/slimvine-out all
```

## Legacy and test targets

The historical prototype targets are kept separate from the provider
bundles:

```sh
sh native/build-jni.sh             # legacy libslimvine-jni.so (JNI prototype)
sh native/build-test.sh            # standalone armel wvtest
sh native/build-atlvdec.sh         # old patched atlvdec helper
sh native/build-provider.sh        # compatibility wrapper for `all`
```

`build-jni.sh` locates a JDK `jni.h` (or honours `JAVA_INC=...` inside the
container) and produces `libslimvine-jni.so` from `common` + the Widevine
backend + `legacy/slimvine_jni.cpp`. `atlvdec` remains a separate historical
helper target from `native/atlvdec/` and is not linked into either plugin.

## GitHub Actions

`.github/workflows/build.yml` runs on push, pull request and manual dispatch.
A native `test` job runs `make -C native test` on `ubuntu-latest`, while the
`armel` job builds the armel artifacts in the stretch container
(`sh native/build.sh "$PWD/dist" all`), verifies the six bundle files,
packages `slimvine-wv.tar.gz`/`slimvine-pr.tar.gz`/`SHA256SUMS`, and uploads
the action artifacts. The release job depends on both jobs. The same
stretch container and Makefile are used locally and in CI, so local and CI
builds share the same glibc target.

On pushes/manual runs for `main`, the workflow also creates a GitHub Release
tagged `build-<run-id>-<run-attempt>-<short-sha>` with the two tarballs and
`SHA256SUMS` attached, so bundles can be downloaded from the Releases page
instead of an Actions run console. Each run creates a new immutable tag; no
tag is ever moved or reused.

## glibc and ABI checks

`verify-artifacts.sh` requires:

- `slimvine-wv.so` and `slimvine-pr.so` export `atl_drm_provider_get`;
- no artifact references a GLIBC symbol newer than 2.24;
- all plugin and probe files exist and are non-empty.

The stretch build (gcc 6) reports at most `GLIBC_2.4`/`GLIBC_2.17` for the
plugins and `GLIBC_2.4` for the probes. A host build with a newer toolchain
is only for compilation checks; release artifacts must be built with the
stretch container/toolchain.
