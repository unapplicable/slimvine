# Tests

The test suite runs host-native (x86_64 or the host architecture) with
Catch2 v2.13.10, vendored as a single header at
`native/tests/third_party/catch2/catch.hpp` (Boost Software License 1.0).
No LG library, Widevine/PlayReady library, TV, emulator or qemu is required.

## Layers and files

| Test binary | Layer under test | Main coverage |
|---|---|---|
| `test_cdm_abi` | `cdm_abi.h` | Struct sizes/offsets, enums, 32/64-bit layout expectations |
| `test_cdm_library` | `cdm_library` | `dlopen`/`dlsym` load, missing path, missing symbol, cached failure, fit/ready state transitions |
| `test_cdm_runtime` | `cdm_runtime` | Open/init failures, promise sessions and fallbacks, reject overloads, key-state mapping, host callbacks, timers, challenge/output-protection/storage-ID, FileIO sanitization/read/write/delete, decrypt input mapping/failures, session teardown |
| `test_provider_core` | `provider_core` / `atl_drm_provider` | Probe/UUID/caps, create/destroy, session lifecycle, key request/response, renewal event/type, query/remove keys, decrypt validation/output modes, free_bytes/log/event hooks |
| `test_widevine_v8`, `test_widevine_v11`, `test_widevine_bad_v8` | `widevine_backend` | v8/v10-v11 selection, v8 table validation mismatch, init/create failure, cbcs reject, stream/video flag mapping, svp 30/40, descriptor metadata |
| `test_playready` | `playready_backend` | v7 adapter, init flags, clear-video/audio `is_video=0`, create/update/load/decrypt failure paths, descriptor metadata |
| `test_provider_integration` | Real host-built plugin `.so` + probe binaries | `dlopen` of split Widevine v8/v11 and PlayReady plugins against stub CDM; caps, license, renewal, decrypt modes, remove/close/destroy, probe exit/output and provider mismatch |

## Stub CDM and test hooks

`native/tests/stubs/stub_cdm.cpp` is compiled into host-native shared
libraries:

- `stub-cdm.so` — implements CDM interfaces 7, 8, 10 and 11 with the webOS
  v8 table including the exact legacy symbol names checked by the Widevine
  v8 validator.
- `stub-cdm-bad-v8.so` — same stub without the v8 validation symbols, used
  to test rejection of an unexpected function table.

The stub is a test artifact only; it is never packaged or installed on a
TV. Its scenarios are selected at instance creation with
`SLIMVINE_STUB_SCENARIO`, a comma-separated token list:

`create_fail`, `init_false`, `reject_create`, `empty_session`,
`empty_promise_with_message`, `reject_v11`, `update_fail`, `renewal`,
`renewal_type0`, `no_keys`, `no_request_message`, `decrypt_error`,
`decrypt_no_key`, `decrypt_null_buffer`, `decrypt_report_video`,
`remove_fail`, `close_fail`, `load_fail`.

`SLIMVINE_STUB_REQUEST` and `SLIMVINE_STUB_RENEWAL` override the stub
message bytes. The real backend files accept compile-time library path
overrides and expose small reset hooks only when built with
`-DSLIMVINE_TEST_HOOKS`; production plugin builds do not define that macro
and keep the hard-coded TV library paths.

Host provider plugins (`slimvine-wv-v8-test.so`, `slimvine-wv-v11-test.so`,
`slimvine-pr-test.so`) and host probes are built under `<OUT>/tests/` for
the integration test and are not release artifacts.

## Running

Local build (default runs the armel build **and** host tests inside the
`debian:stretch-slim` nerdctl/docker container):

```sh
sh native/build.sh
```

On a native host with a C++ compiler and `make`:

```sh
make -C native test
make -C native OUT=/tmp/slimvine-test test
```

Armel artifacts only, without tests:

```sh
sh native/build.sh /path/to/out all
```

Catch2 test filters work as usual:

```sh
work/native/tests/test_cdm_runtime "[cdm_runtime]"
work/native/tests/test_provider_integration "Widevine v8*"
```

GitHub Actions runs `make -C native test` in a native `ubuntu-latest` job
and runs the armel build in the stretch container; the snapshot release job
depends on both jobs succeeding.
