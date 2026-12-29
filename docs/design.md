# slimvine integration design

## Goal

Keep WebOS-ATL's Android API surface, DRM contract, fallback behaviour,
plugin loading/probing and decoder integration independent of platform DRM
implementations, while slimvine implements the TV/platform backends behind a
stable native provider ABI.

- **WebOS-ATL** owns Android `MediaDrm`/`MediaCrypto`/`MediaCodec`,
  built-in ClearKey, the provider registry and ABI header, probing,
  capability intersection, generic MediaCodec DRM descriptors and the
  manager/launcher.
- **slimvine** owns the TV CDM host/runtime, Widevine and PlayReady backends,
  their capabilities, isolated probes and plugin bundles.

WebOS-ATL must build, launch and play clear/ClearKey content identically on
every supported TV with no slimvine installed or when probing fails.

## Architecture

```
App / Media3 / other Android players
   ↓ Android APIs
WebOS-ATL api-impl
  MediaDrm / MediaCrypto / MediaCodec
   ↓ internal DRM SPI (Java) + provider loader
WebOS-ATL provider registry
   ├── built-in ClearKey backend (always available)
   ├── built-in L3 stub fallback
   └── dlopen(RTLD_LOCAL) plugins
          ├── slimvine-wv.so   Widevine backend
          └── slimvine-pr.so   PlayReady backend
                  ↓
        common CDM runtime + backend
                  ↓
        TV CDM libraries + sessions/licence/decrypt
   ↓ generic MediaCodec DRM descriptor (`native_set_drm`, per stream)
atlvdec / Starfish decoder pipeline
   ↓ TV decoder pipeline
```

## Provider boundaries

slimvine ships two provider shared objects rather than one combined binary:

- `slimvine-wv.so` / `slimvine-wv-probe` — Widevine UUID only,
  `WIDEVINE_MODULAR`, secure pipeline for video, SVP metadata version 30/40.
- `slimvine-pr.so` / `slimvine-pr-probe` — PlayReady UUID only,
  `PLAYREADY`, currently clear video/audio output with no secure-pipeline
  flag.

Each bundle has its own `manifest.json`, entry `.so`, probe and priority.
The manager can enable, disable or replace either provider independently.
Within the slimvine repository they share `native/common/` (CDM interface
declarations, loader, host runtime, provider ABI core, logging) while each
backend lives in its own directory and is linked into only its own shared
object. This keeps security claims and failure modes explicit: a missing
Widevine library does not disable PlayReady probing and vice versa.

PlayReady's current clear-output mode is deliberately not presented as
equivalent to Widevine L1; see `docs/playready.md`. If secure PlayReady
output is pursued later, it requires a process-architecture solution for the
app-process decrypt context rather than only a packaging change.

## Responsibilities

**WebOS-ATL owns:**

- Android API semantics in `MediaDrm`, `MediaCrypto`, `MediaCodec`,
  `MediaCodecInfo` (and optionally later NDK DRM/media APIs).
- Built-in ClearKey and the L3/no-CDM compatibility stub.
- Provider registry, ABI header, loading, isolated probing, capability
  intersection and failure isolation.
- Generic MediaCodec → `atlvdec` DRM metadata and decoder capability
  probing.
- Manager/launcher settings, per-app overrides, plugin discovery and reports.

**slimvine owns:**

- Platform implementations of `atl_drm_provider`: the TV CDM runtime,
  Widevine v8/v10/v11 support, PlayReady v7 support, and future backends.
- Probing the TV environment and reporting backend capabilities.
- CDM session/licence/key handling, SVP metadata/secure-path output,
  clear-output fallback and platform licence storage.
- Standalone tests and plugin bundles (`manifest.json`, `.so`, probe).

No slimvine code patches WebOS-ATL files, `api-impl.jar`, `atlvdec`, or
wrapper scripts. No `/tmp/slimv` runtime symlink farm or global per-DRM app
env is required by the production provider path.

## Java cut-out and backend selection

ATL exposes a provider SPI keyed by Android DRM UUID/key system:

- Built-in ClearKey is always registered. External providers declare which
  UUIDs they serve in capabilities. Different schemes coexist in one app.
- One `MediaDrm` instance binds to one UUID and one provider for its lifetime;
  backends never switch mid-session and there is no silent fallback from a
  failing Widevine licence/decrypt to another provider. A new MediaDrm/session
  can negotiate again from current capabilities.
- If several providers advertise the same UUID, selection is deterministic:
  filter by ABI/arch/probe readiness, filter by effective capability for the
  requested UUID/mime/security level and decoder support, rank by manifest
  priority (and effective security), instantiate the selection. Built-in
  L3 stub/no-DRM remains the last fallback unless `ATL_DRM_STUB=0`.
- ClearKey stays built-in and independent of slimvine probing/loading.
- Provider errors become normal `MediaDrmException`/
  `UnsupportedSchemeException`, never leaked linker errors.

## Native provider ABI

The C ABI is `native/include/atl_drm_provider.h` (pinned from WebOS-ATL):

- Plain C boundary, versioned/struct-sized inputs and outputs, fixed error
  buffers, no exceptions across the boundary.
- Entry point:
  `const atl_drm_provider *atl_drm_provider_get(uint32_t abi_version)`.
- Providers are loaded with `dlopen(..., RTLD_LOCAL)` by ATL's native loader,
  not through provider-owned JNI symbols tied to ATL Java classes.
- Operations cover probe/caps, create/destroy, session open/close, key
  request/response, key status/removal, per-sample decrypt with CryptoInfo
  fields/subsamples/pattern/PTS, buffer free and asynchronous renewal/key
  events.
- Capabilities include UUID/key system, security level, output mode,
  `drmType`, `svpVersion`, algorithms, priority and flags.

slimvine's common provider core maps this ABI onto the common CDM runtime; the
two backend translation units only supply descriptor metadata and module
lifecycle/adapter code. See `docs/provider.md` and `docs/cdm-abi.md`.

## Decoder descriptor and effective security

WebOS-ATL asks the selected backend what a codec needs:

- Widevine video: secure-pipeline descriptor with `WIDEVINE_MODULAR` and
  `svpVersion` (30 on webOS 4 v8, 40 on newer interface). Video samples carry
  encrypted bytes plus SVP metadata into `atlvdec`/Starfish. `svpVersion` is
  emitted under `externalStreamingInfo`, matching the pipeline contract.
- Widevine audio: clear samples from the CDM audio path, normal decoder.
- PlayReady video/audio: clear samples (`ATL_DRM_OUTPUT_CLEAR`, no DRM
  descriptor), normal hardware decoder path.
- ClearKey/clear content: no DRM descriptor; existing software AES-CTR and
  clear pipeline paths are unchanged.

Native MediaCodec passes the descriptor per stream (`native_set_drm`), not via
global env. A `Secure -> Clear -> Secure` transition opens each stream/period
with its own descriptor. Old/new `atlvdec` and runtime combinations degrade
to no L1 rather than breaking clear/ClearKey playback.

ATL never reports L1 merely because a CDM opened. Effective capability is the
intersection of:

1. provider capability (CDM present, scheme/security/SVP capability),
2. `atlvdec`/TV decoder capability for required `drmType` + `svpVersion`,
3. current app/runtime configuration/probe state.

## Cross-TV safety and failure isolation

- A manifest declares ABI/arch/entry/probe/priority; incompatible plugins are
  ignored.
- Probes run in an isolated short-lived child with a timeout under the app's
  loader environment. They are cheap and side-effect free: readable TV library
  plus provider ABI/capability check. A crash/timeout means unavailable, not
  a broken app launch.
- In-process calls check ABI/struct size, dynamic load errors and null returns;
  providers do no side-effectful work at library load time.
- Missing provider, failed probe, ABI mismatch or `ATL_DRM=0` leaves ClearKey +
  L3 stub behavior on every TV.
- Provider storage is app-private via `ATL_DRM_STORAGE_DIR`; no shared
  `/tmp/slimvine-cdm` is used when the manager supplies per-app storage.
- Root/non-root or TV firmware differences stay inside slimvine backends
  behind capabilities; WebOS-ATL does not branch on TV model/root.

## Repository layout (slimvine)

```
native/
  include/atl_drm_provider.h   provider ABI contract
  common/                      CDM interface declarations, loader, host runtime,
                               provider core, probe source, logging
  widevine/                    Widevine module selection/adapter/descriptor
  playready/                   PlayReady v7 adapter/descriptor
  release/slimvine-wv/         plugin manifest
  release/slimvine-pr/         plugin manifest
  legacy/                      historical JNI bridge source
  atlvdec/                     historical patched test helper source
  Makefile, build.sh, scripts/ cross build and verification
java/                          historical prototype Java overlay
tests/                         standalone Widevine CDM smoke test
docs/                          design, interface, backend, build, integration,
                               test matrix and prototype notes
```

## Rollout and validation state

The provider ABI cut-out, split backends and plugins are implemented. TV
validation of the underlying provider logic is recorded in
`docs/test-matrix.md`; the split binary build is checked by the armel stretch
build and GitHub Actions. Implementation details and historical deployment
context are in `docs/integration.md`.
