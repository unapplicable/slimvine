# slimvine integration design

Status: design proposal (2026-12-29), based on the working prototype in `docs/prototype.md`.

## Goal

Move slimvine from the prototype (patched `api-impl.jar`, symlinked runtime, global
`SLIMVINE_WIDEVINE` env, TV-specific `atlvdec`) to a maintainable split:

- **WebOS-ATL** owns the Android API surface, the generic DRM contract, fallback behaviour,
  plugin loading/probing, and generic decoder-pipeline DRM metadata.
- **slimvine** owns the TV/platform implementation behind a stable native provider ABI:
  WebOS Widevine CDM access (webOS 4 v8 today, other webOS/root/helper backends later),
  session/license/decrypt logic, platform probing and standalone tests.

WebOS-ATL must build, launch and play clear/ClearKey content identically on every supported
TV with no slimvine installed or when slimvine probing fails.

## Architecture

```
App / Media3 / other Android players
   ↓ Android APIs
WebOS-ATL api-impl
  MediaDrm / MediaCrypto / MediaCodec
   ↓ stable internal DRM SPI (Java)
WebOS-ATL native DRM loader  ──dlopen──▶  slimvine plugin
   │                                      (libslimvine.so)
   │                                      TV CDM access, sessions, licenses, decrypt
   ↓ generic MediaCodec DRM descriptor
atlvdec / proto / Starfish-NDL / root helper pipeline
   ↓ TV decoder pipeline
```

### Responsibilities

**WebOS-ATL owns:**

- Android API semantics in `MediaDrm`, `MediaCrypto`, `MediaCodec`, `MediaCodecInfo` and
  optionally later the NDK `AMediaDrm`/`AMediaCodec` APIs.
- Built-in ClearKey backend and the existing L3/no-CDM compatibility stub.
- The provider registry, ABI header, loading, probing, capability intersection and failure
  isolation.
- Generic MediaCodec → `atlvdec` DRM metadata and decoder capability probing.
- Manager/launcher settings, per-app overrides, report classification and plugin discovery.

**slimvine owns:**

- Platform implementations of the provider ABI: webOS 4 `libwvcdm_shared.so` v8 today,
  future webOS 5+ wrapper/Luna/root-helper variants, PlayReady or other backends later.
- Probing the actual TV firmware/environment and deciding which backend can work.
- CDM session/license/key handling, SVP metadata/secure-path output, platform license
  storage.
- Standalone tests and the provider plugin bundle (`manifest.json`, `.so`, optional probe
  binary).

No slimvine code patches WebOS-ATL files, `api-impl.jar`, `atlvdec`, or wrapper scripts.
No `/tmp/slimv` runtime symlink farm or global app env for a specific DRM.

## 1. WebOS-ATL Java cut-out

Add an ATL-owned package, e.g. `android.atl.drm`:

- `AtlDrmManager`: discovers providers, reads probe results, selects a backend per key
  system/UUID, caches capability state.
- `DrmBackend` / `DrmCryptoBackend` / `DrmSession` interfaces.
- `DrmCapabilities`: key systems/UUIDs, max/effective security level, properties,
  algorithms, supported sample schemes, provisioning/offline flags, decoder requirements
  (`drmType`, `svpVersion`, `secure-pipeline` vs `clear-output`) and provider metadata.
- `DrmDecryptRequest` / `DrmDecryptResult`: sample bytes + output mode (`CLEAR` software
  output or `SECURE_PIPELINE` packet), plus descriptor metadata.
- Event callbacks for key status, expiration and license renewal messages.

### Backend selection and coexistence

Multiple backends can be **registered and loaded simultaneously**:

- The registry is keyed by Android DRM UUID/key system. Built-in ClearKey is always
  registered; external providers declare which UUIDs they serve in their capabilities.
- Different schemes naturally coexist in the same app/process: a Media3 player can play a
  ClearKey stream and a Widevine stream in the same session; each `MediaDrm` /
  `MediaCrypto` / `MediaCodec` carries a handle to the backend that owns that session.
- External provider libraries are loaded on demand (or probe-loaded once) with
  `RTLD_LOCAL`; one library can serve several key systems, or several provider libraries
  can be installed side by side.
- One `MediaDrm` instance is bound to one UUID and selects exactly one backend for its
  lifetime. Backends are never switched mid-session; there is no silent fallback from a
  failing Widevine license/decrypt to another Widevine backend. A new `MediaDrm`/session
  can negotiate again based on current capabilities/config.
- If several providers advertise the same key system, selection is deterministic:
  1. filter by ABI/arch/probe-ready,
  2. filter by effective capability for requested UUID/mime/security level (including
     decoder pipeline support),
  3. rank by manifest priority (then effective security level),
  4. instantiate the selected backend; built-in L3 stub/no-DRM remains the last fallback
     for Widevine/PlayReady so existing apps still launch and fail cleanly at key request
     unless `ATL_DRM_STUB=0`.
- **ClearKey stays built-in and always available.** slimvine loading successfully does not
  disable or shadow ClearKey. ClearKey samples continue through the existing software
  AES-CTR path and are queued clear to the decoder, independent of slimvine/secure-pipeline
  state. External providers should not override the ClearKey UUIDs by default; an explicit
  override setting can be added later if ever needed.
- Base selection policy: external provider for Widevine/PlayReady when probe succeeds;
  built-in ClearKey for ClearKey; built-in L3 stub for unsupported UUIDs/no provider; no DRM
  when `ATL_DRM_STUB=0` and no provider.

`MediaDrm` becomes a thin Android facade:

- Constructor asks `AtlDrmManager` for a backend for the UUID; if none, falls back to the
  built-in stub/ClearKey logic.
- `getPropertyString`, `getMaxSecurityLevel`, `isCryptoSchemeSupported`, `openSession`,
  `getKeyRequest`, `provideKeyResponse`, `queryKeyStatus`, `getSecurityLevel`,
  `closeSession`, `release` and listeners delegate to the backend.
- Provider errors are converted to normal Android exceptions (`MediaDrmException`,
  `UnsupportedSchemeException`), never leaked `UnsatisfiedLinkError`/`LinkageError`.
- `MediaCrypto` stores the selected backend session handle rather than UUID/session-only
  bytes.
- `MediaCodec.queueSecureInputBuffer` calls a generic crypto helper (replacing prototype
  `SlimvineMediaCodec` with `AtlMediaCodecCrypto`) that delegates to the codec's
  `MediaCrypto` backend, then queues clear or secure-pipeline bytes.
- ClearKey (`AtlClearKey`/`AtlAes`) moves behind the same backend interface as the built-in
  implementation, preserving current ClearKey behavior.

## 2. Native ABI and loader in WebOS-ATL

Use a plain C ABI in WebOS-ATL:

- Header `atl_drm_provider.h` with `ATL_DRM_ABI_VERSION`, `struct_size`/version fields in
  input/output structs, fixed UTF-8 error buffers and no C++ exceptions across boundaries.
- Entry point: `const atl_drm_provider *atl_drm_provider_get(uint32_t abi_version)`.
- Provider `.so` loaded with `dlopen(..., RTLD_LOCAL)` by an ATL-owned JNI/native loader
  (inside the existing `libtranslation_layer_main.so` or a small ATL JNI shim), not via
  provider-provided JNI symbols tied to ATL Java class names and not via a provider jar.
- ABI operations:
  - `probe()` returning capabilities for the current environment;
  - provider/session create/destroy;
  - key request, provide key response, close, key status, query properties;
  - decrypt sample with codec context (audio/video, mime, codec name, CryptoInfo fields,
    subsamples, pattern, PTS);
  - callbacks for renewal/key status/expiration/session lost.
- Capabilities include `drmType`, `svpVersion`, security level, output mode, key systems,
  schemes and properties.

## 3. Generic MediaCodec → atlvdec descriptor

Replace the prototype global `SLIMVINE_WIDEVINE` env with per-stream/per-codec metadata:

- `MediaCodec.configure(..., MediaCrypto crypto, ...)` asks the backend what the decoder
  needs (for example secure pipeline `WIDEVINE_MODULAR`, `svpVersion=30`, or no DRM for
  clear software output).
- Native `MediaCodec` JNI passes the descriptor to `atlvdec` for that stream.
- Extend `atlvdec` protocol backwards-compatibly: keep the existing open struct layout and
  add an optional versioned DRM config/control message (or explicit protocol negotiation).
  An old wrapper `atlvdec` with a newer runtime, or a newer wrapper with an older runtime,
  must still play clear streams and must report DRM/secure-pipeline unavailable rather than
  break.
- `native/atlvdec/sf.c` `build_load()` emits `option.drm` and `option.externalStreamingInfo.svpVersion` from the received
  descriptor, not from an env variable, and only for streams that need the secure pipeline.
- `native/atlvdec/caps.c` / `hwcaps.json` / handshake advertise which `drmType` +
  `svpVersion` the TV decoder path supports. TV firmware/model specifics stay in
  WebOS-ATL's `atlvdec`, not slimvine.
- When a provider returns clear software samples (for example a future L3-capable backend),
  the descriptor is `NONE` and the normal clear decoder path is used.

### Effective security level

Never report L1 merely because a CDM opened. Compute effective capability by intersecting:

1. provider capability (CDM loaded, scheme/L1/SVP capability),
2. `atlvdec`/TV decoder capability for required `drmType` + `svpVersion`,
3. current app/runtime configuration/probe state.

Only then return `L1` / `SECURITY_LEVEL_HW_SECURE_ALL`. Otherwise fall back to the L3
stub/no-DRM behavior. This prevents apps on other TVs from selecting an L1 stream that
cannot be decoded.

## 4. Cross-TV safety, root/non-root and failure isolation

- **Plugin manifest**: ABI version/range, architecture, provider entry, optional probe
  executable, manifest priority and declared capabilities. Incompatible/wrong-arch plugins
  are ignored.
- **Isolated probe before enabling**: run provider `probe` in a separate short-lived child
  with a timeout, under the same TV/app jail/user and loader environment as the app. It
  checks host libraries/symbols, CDM create/destroy, required device/IPC access, and that
  the decoder helper supports the required DRM descriptor. Cache results keyed by runtime
  image, TV firmware/kernel, provider build hash and app/jail context. A crash or timeout
  means "provider unavailable", never a broken app launch.
- **In-process calls remain defensive**: check ABI/struct sizes, dynamic load errors and
  null returns; wrap provider errors. Providers are not allowed side-effectful work at
  library load time.
- **Default off/fallback on**: missing provider, failed probe, ABI mismatch or
  `ATL_DRM=0` leaves today's ClearKey + L3 stub behavior intact on every TV.
- **Root vs non-root**: slimvine can implement in-process CDM, Luna/IPC or root-helper
  backends behind the same ABI. WebOS-ATL does not branch on root or TV model; it only
  consumes proven capabilities.
- **Plugin directory & storage**: manager scans a manager-provisioned provider directory
  (`rt/drm/<name>` packaged, `run/drm/<name>` sideloaded), passes generic env such as
  `ATL_DRM_PROVIDER_DIR`, `ATL_DRM_PROVIDER`, and an app-private `ATL_DRM_STORAGE_DIR`
  only after probe success. No `/tmp/slimvine-cdm`; persistent CDM/license files live in
  app-private storage.
- **Old/new wrapper compatibility**: old `atlvdec` + new runtime and new `atlvdec` + old
  runtime both degrade to no L1; clear/software/ClearKey paths remain untouched.

## 5. Repository boundary and packaging

**WebOS-ATL**

- `src/api-impl/android/atl/drm/*` — SPI/registry, built-in ClearKey/stub backends.
- `MediaDrm`, `MediaCrypto`, `MediaCodec` — generic delegation only.
- `src/api-impl-jni/...` or small native loader — C ABI loader + JNI bridge.
- `native/atlvdec/` — generic DRM config in `proto.h`, `sf.c`, `caps.c`, negotiation.
- `manager/` — plugin scan, probe cache, settings, reports.
- `docs/drm-provider-abi.md` + `atl_drm_provider.h` — the contract; header copied/vendored
  by slimvine at a pinned commit, with contract tests against a mock provider.

**slimvine**

- `provider/` — implementation of `atl_drm_provider`; current native CDM host
  (`cdm.cpp`) becomes the webOS 4 v8 backend.
- `backends/` — webOS-version/model/root backend implementations and probe logic.
- `release/` — plugin bundle (`manifest.json`, `libslimvine.so`, optional
  `slimvine-probe`).
- Standalone tests (current `wvtest`) + ABI contract test.

## 6. Suggested rollout

1. **WebOS-ATL cut-out**: Java SPI + built-in ClearKey/stub behind it, native ABI loader,
   generic MediaCodec DRM descriptor and backwards-compatible `atlvdec` protocol + hwcaps;
   manager plugin/probe scaffolding. No behavior change without a plugin.
2. **slimvine provider**: port current `cdm.cpp`/JNI bridge to the C ABI; capabilities for
   webOS 4 v8 (`WIDEVINE_MODULAR`, `svpVersion=30`, L1 when decoder supports it, CENC only);
   plugin manifest + probe; adapt standalone tests.
3. **Validation matrix**:
   - no plugin installed: ATL behaves as before; ClearKey works;
   - probe failure/missing lib/wrong TV simulation: no crash, L3 stub fallback;
   - target TV: effective L1, Media3 L1/CENC works; cbcs fails cleanly;
   - old wrapper `atlvdec` with new runtime: DRM/L1 not advertised;
   - ClearKey + Widevine both used in one app/process.
