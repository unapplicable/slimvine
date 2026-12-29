# slimvine WebOS-ATL providers

slimvine supplies two independent WebOS-ATL DRM provider plugins:

| Plugin | Shared object | Probe | UUID / key system |
|---|---|---|---|
| Widevine | `slimvine-wv.so` | `slimvine-wv-probe` | `edef8ba9-79d6-4ace-a3c8-27dcd51d21ed` / `com.widevine.alpha` |
| PlayReady | `slimvine-pr.so` | `slimvine-pr-probe` | `9a04f079-9840-4286-ab92-e65be0885f95` / `com.microsoft.playready` |

Both implement WebOS-ATL's `atl_drm_provider.h` C ABI (`native/include/atl_drm_provider.h`,
the contract pinned from WebOS-ATL). The previous single `libslimvine.so`
bundle is replaced by these two shared objects; each source tree contains
only its own backend and the common runtime. The legacy JNI prototype
library is separate and is now named `libslimvine-jni.so`.

## Source structure

```
native/
  include/atl_drm_provider.h      C ABI contract
  common/
    cdm_abi.h                     webOS CDM interface declarations
    cdm_library.{h,cpp}           dlopen/dlsym loader and per-process fit state
    cdm_runtime.{h,cpp}           host callbacks, promises, sessions, files, decrypt
    provider_core.{h,cpp}         generic atl_drm_provider implementation
    probe.c                       isolated probe compiled per plugin
    log.{h,c}                     timestamped stderr logging
  widevine/
    widevine_backend.cpp          Widevine library selection, v8 validation, adapter,
                                  capabilities descriptor
  playready/
    playready_backend.cpp         PlayReady v7 adapter and capabilities descriptor
  legacy/slimvine_jni.cpp         old JNI prototype bridge
  release/slimvine-{wv,pr}/manifest.json
  Makefile, build.sh, scripts/
  atlvdec/                        historical test-pipeline sources
```

Each plugin links `common/*` plus exactly one backend translation unit. The
backend defines `slimvine_provider_descriptor()`; `provider_core.cpp` maps
that descriptor into the provider ABI. There is no Widevine code in
`slimvine-pr.so` and no PlayReady code in `slimvine-wv.so`. Both expose the
same C entry point:

```c
const atl_drm_provider *atl_drm_provider_get(uint32_t abi_version);
```

Probe binaries load one shared object with `RTLD_NOW | RTLD_LOCAL`, call
`atl_drm_provider_get`, and call `probe_fn` with their own UUID only. A probe
exit of 0 means the specific backend's TV library is present and the provider
reports a usable device. Probes are side-effect free: they check readability
and capabilities without creating a CDM instance.

## ABI operations

- `probe_fn` rejects UUIDs not owned by that provider, fills `atl_drm_caps`
  from the descriptor and backend (`WIDEVINE_MODULAR` + secure-pipeline flag,
  or `PLAYREADY` + clear output), and reports L1/max 5 as the adapter
  capability.
- `create_fn` opens a common CDM runtime and creates the ProviderState event
  mapping. `destroy_fn` closes sessions and destroys the module.
- `open_session_fn` reserves the Android MediaDrm session ID.
- `get_key_request_fn` creates a CDM session on the first request, or returns
  the stored CDM renewal message for an existing session. It maps mime types
  containing `webm` to WebM init data and everything else to CENC.
- `provide_key_response_fn` calls `UpdateSession`.
- `set_event_callback_fn` receives `ATL_DRM_EVENT_KEY_REQUIRED` for CDM
  message type 1 (renewal), translated to the Android session ID.
- `last_key_request_type_fn` reports initial vs renewal for the session.
- `decrypt_fn` maps CryptoInfo fields and subsamples into the common sample
  descriptor, calls the CDM backend, frees/returns provider-owned output and
  reports the output mode (`SECURE_PIPELINE` for Widevine video, `CLEAR` for
  PlayReady and all audio).
- `free_bytes_fn` releases provider output buffers.

`query_key_status_fn` currently returns indefinite remaining durations and
`remove_keys_fn` forwards session removal to the CDM runtime. The shared
provider core is identical for both plugins except for descriptor metadata
and backend calls.

## Storage and environment

- `ATL_DRM_STORAGE_DIR` is set per app by the WebOS-ATL manager launcher;
  `SLIMVINE_CDM_DIR` is used by standalone tools/tests; otherwise
  `/tmp/slimvine-cdm` is used.
- Per-key-system files live under `<storage>/<key_system>/`.
- PlayReady stores its HDS under `$HOME/.mediadrm/playready`, creating a
  writable private home under `<storage>/home` if needed.
- `SLIMVINE_DEBUG_DECRYPT=1` enables decrypt call diagnostics.

## Plugin bundles and deployment

Builds produce ready-to-install directories:

```
slimvine-wv/
  manifest.json
  slimvine-wv.so
  slimvine-wv-probe
slimvine-pr/
  manifest.json
  slimvine-pr.so
  slimvine-pr-probe
```

Manifest contents:

```json
{"name":"slimvine-wv","arch":"arm","abi":1,"entry":"slimvine-wv.so","probe":"slimvine-wv-probe","priority":10}
{"name":"slimvine-pr","arch":"arm","abi":1,"entry":"slimvine-pr.so","probe":"slimvine-pr-probe","priority":9}
```

Install each bundle as its own directory under the manager's writable plugin
root, e.g.:

```
/media/developer/apps/usr/palm/applications/io.github.sarahahzub.webosatl/run/drm/slimvine-wv/
/media/developer/apps/usr/palm/applications/io.github.sarahahzub.webosatl/run/drm/slimvine-pr/
```

For each enabled plugin the manager runs its probe against the entry shared
object and writes an `ENV_ATL_DRM_PROVIDER=...` line in `run/drm/active.conf`.
The ABI supports multiple provider paths separated by `:`; ATL selects a
provider per UUID/session based on capabilities and manifest priority.
Clearkey stays built into ATL and is unaffected by either plugin being present
or absent. A TV without the corresponding library or with a failed probe
degrades to the built-in ClearKey/stub path; apps still launch.

The historical combined binary was installed under `run/drm/slimvine/`.
When replacing it with the split plugins, remove the old directory or replace
it with the two plugin directories and regenerate `active.conf` through the
manager plugin scan; do not keep both combined and split providers enabled for
the same UUID.

## Capability summary

| | `slimvine-wv.so` | `slimvine-pr.so` |
|---|---|---|
| Key system | Widevine | PlayReady |
| TV library | `libwidevine-wrapper.so` or `libwvcdm_shared.so` | `libplayreadycdmadapter.so` |
| CDM interface | 11/10, or validated v8 | v7 |
| DRM type | `WIDEVINE_MODULAR` | `PLAYREADY` |
| SVP version | 30 (v8) / 40 (newer) | 30 reported |
| Video output | secure pipeline (SVP metadata) | clear bytes |
| Audio output | clear | clear |
| Secure-pipeline flag | set | not set |
| Priority | 10 | 9 |

See `docs/widevine.md`, `docs/playready.md`, `docs/cdm-abi.md`,
`docs/integration.md`, `docs/build.md` and `docs/test-matrix.md` for the
backend, interface, integration, build and historical TV verification details.
