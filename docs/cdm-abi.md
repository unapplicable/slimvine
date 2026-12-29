# webOS CDM interface design

This document is the interface design that slimvine's clean-room host and
backend implementations are written against. It records the ABI, layouts,
call ordering and platform behaviour of the TV's DRM modules. It does not
describe or reference any other implementation.

The implementation lives in:

- `native/common/cdm_abi.h` — minimal C++ declarations for the four module
  interfaces and their host callbacks.
- `native/common/cdm_runtime.cpp` — shared host object, promise/session
  state, file storage, timers, events and sample dispatch.
- `native/widevine/widevine_backend.cpp` — Widevine library selection, v8
  table validation and adapters.
- `native/playready/playready_backend.cpp` — PlayReady v7 adapter.

## Modules on the TV

The TV exposes DRM implementations as shared libraries with a small C entry
point set and a C++ virtual table per instance. The libraries are loaded at
runtime; none of them is redistributed by slimvine.

| Backend | Library | Init symbol | Interface |
|---|---|---|---|
| Widevine, newer webOS | `/usr/lib/libwidevine-wrapper.so` | `InitializeCdmModule_10` | 11 (+ 10) |
| Widevine, webOS 4 | `/usr/lib/libwvcdm_shared.so` | `InitializeCdmModule` | 8 |
| PlayReady, webOS 4 | `/usr/lib/libplayreadycdmadapter.so` | `InitializeCdmModule` | 7 |

Each library is opened with `dlopen(..., RTLD_NOW | RTLD_LOCAL)` and is never
unloaded. Its init symbol, `CreateCdmInstance(version, key_system,
key_system_size, get_host, user_data)` and optional `GetCdmVersion()` are
resolved with `dlsym`. The init symbol is called once before creating any
instance.

For Widevine the newer wrapper is preferred when it is readable. The webOS 4
library only offers interface 8. For a library that advertises interface `N`,
slimvine tries `CreateCdmInstance` with versions in descending order
(`11, 10, 8` for Widevine; `7` for PlayReady) while staying at or below `N`.
An instance cannot be upgraded between versions after creation.

A failed load or creation marks the selected library unusable for the rest of
the process. This prevents repeated crashes or slow failures in later sessions
on the same TV boot. Probe calls only check that the library file is readable;
they do not instantiate a module or start threads.

## Common model

A CDM instance owns sessions and receives asynchronous callbacks through a
host object supplied by slimvine:

1. Key requests are created from init data (PSSH / key IDs / WebM init data).
2. Licence responses are applied with `UpdateSession`.
3. The module reports messages, key changes, expiration, session closure and
   decryption results.
4. Every promise-taking call carries a `promise_id`. The module resolves or
   rejects that promise later, possibly from its own thread.

The host serializes calls into the module with a recursive mutex. Callbacks
may arrive on module threads; replies that must be delivered asynchronously
(file I/O, timer expiry, a platform challenge response, output protection
status, storage ID) are posted to one dedicated host task thread and take the
call mutex before entering the module again. This avoids calling a module
recursively from inside one of its own callbacks.

Promise handling keeps the first completion received for an ID. The webOS 4
Widevine wrapper can resolve a create-session promise twice, first with the
session ID and once more without an ID after the first message. If the
promise resolves without a session ID but a new message announced a session
ID during that operation, the announced ID is used.

## Interface 7 (PlayReady v7)

The v7 table is a 32-bit ARM C++ vtable. The methods appear in this order:

| Slot | Method |
|---|---|
| 0 | `SetServerCertificate(promise, data, size)` |
| 1 | `CreateSessionAndGenerateRequest(promise, session_type, init_data_type_string, type_size, init_data, size)` |
| 2 | `LoadSession(promise, session_type, session_id, size)` |
| 3 | `UpdateSession(promise, session_id, size, response, size)` |
| 4 | `CloseSession(promise, session_id, size)` |
| 5 | `RemoveSession(promise, session_id, size)` |
| 6 | `TimerExpired(context)` |
| 7 | `Decrypt(input_buffer, decrypted_block)` |
| 8 | `InitializeAudioDecoder(config)` |
| 9 | `InitializeVideoDecoder(config)` |
| 10 | `DeinitializeDecoder(stream_type)` |
| 11 | `ResetDecoder(stream_type)` |
| 12 | `DecryptAndDecodeFrame(input_buffer, video_frame)` |
| 13 | `DecryptAndDecodeSamples(input_buffer, audio_frames)` |
| 14 | `OnPlatformChallengeResponse(response)` |
| 15 | `OnQueryOutputProtectionStatus(result, link_mask, protection_mask)` |
| 16 | `Destroy()` |

There is no `Initialize` method in v7. Its init-data type is a string
(`"cenc"`, `"keyids"` or `"webm"`), unlike v8+ where it is an enum. The
`Decrypt` input uses the padded legacy layout described below.

Host v7 has: `Allocate`, `SetTimer`, `GetCurrentWallTime`,
`OnResolveNewSessionPromise`, `OnResolvePromise`, `OnRejectPromise`,
`OnSessionMessage` (including legacy destination URL arguments),
`OnSessionKeysChange`, `OnExpirationChange`, `OnSessionClosed`,
`OnLegacySessionError`, `SendPlatformChallenge`, `EnableOutputProtection`,
`QueryOutputProtectionStatus`, `OnDeferredInitializationDone`, and
`CreateFileIO`. `CreateFileIO` returns null for v7 modules; PlayReady keeps
its persistent data in its own `$HOME/.mediadrm/playready` store instead.

## Interface 8 (webOS 4 Widevine v8)

The v8 table has a different order and two additional webOS entries:

| Slot | Method |
|---|---|
| 0 | `Initialize(allow_distinctive_identifier, allow_persistent_state)` |
| 1 | `SetServerCertificate` |
| 2 | `CreateSessionAndGenerateRequest(promise, session_type, init_data_type_enum, data, size)` |
| 3 | `LoadSession` |
| 4 | `UpdateSession` |
| 5 | `CloseSession` |
| 6 | `RemoveSession` |
| 7 | `TimerExpired` |
| 8 | `Decrypt(legacy_input_buffer, decrypted_block)` |
| 9 | webOS reserved entry |
| 10 | `InitializeAudioDecoder` |
| 11 | `InitializeVideoDecoder` |
| 12 | `DeinitializeDecoder` |
| 13 | `ResetDecoder` |
| 14 | `DecryptAndDecodeFrame` |
| 15 | `DecryptAndDecodeSamples` |
| 16 | `OnPlatformChallengeResponse` |
| 17 | `OnQueryOutputProtectionStatus` |
| 18 | webOS reserved entry |
| 19 | `Destroy()` |

`Initialize` completes synchronously; the v8 host interface has no
`OnInitialized` callback. After `Initialize` returns, slimvine treats the
instance as initialized. The module does not support `GetStatusForPolicy`,
`OnStorageId` or cbcs; the common adapter rejects those requests explicitly.

The two webOS-only slots make the table differ from a plain public v8 table.
Before calling through a v8 instance, slimvine verifies three known slots
against symbols exported by the library: slot 8 (Decrypt), slot 17
(OnQueryOutputProtectionStatus) and slot 19 (Destroy). If any slot does not
match, slimvine refuses the instance instead of risking a wrong function call.

## Interfaces 10 and 11 (newer Widevine)

Interfaces 10 and 11 use the same table layout for the methods slimvine
calls:

| Slot | Method |
|---|---|
| 0 | `Initialize(allow_distinctive_identifier, allow_persistent_state, use_hw_secure_codecs)` |
| 1 | `GetStatusForPolicy(promise, policy)` |
| 2 | `SetServerCertificate` |
| 3 | `CreateSessionAndGenerateRequest` |
| 4 | `LoadSession` |
| 5 | `UpdateSession` |
| 6 | `CloseSession` |
| 7 | `RemoveSession` |
| 8 | `TimerExpired` |
| 9 | `Decrypt(input_buffer_v2, decrypted_block, stream_type)` |
| 10 | `InitializeAudioDecoder` |
| 11 | `InitializeVideoDecoder` |
| 12 | `DeinitializeDecoder` |
| 13 | `ResetDecoder` |
| 14 | `DecryptAndDecodeFrame` |
| 15 | `DecryptAndDecodeSamples` |
| 16 | `OnPlatformChallengeResponse` |
| 17 | `OnQueryOutputProtectionStatus` |
| 18 | `OnStorageId(version, storage_id, storage_id_size)` |
| 19 | `Destroy()` |

The webOS build of the newer interface takes a `StreamType` third argument in
`Decrypt`; the stock upstream signature has two arguments. The host callback
interfaces 10 and 11 have `OnInitialized`, `OnResolveKeyStatusPromise`,
`OnSessionMessage` without legacy URL arguments, and `RequestStorageId`.
Host 11 additionally has `ReportMetrics`.

After `CreateCdmInstance` succeeds, `Initialize` is called with flags selected
by the backend and slimvine waits up to 15 seconds for `OnInitialized`.

## Input buffer layouts

### Legacy padded layout (v7 and v8)

On 32-bit ARM the fields are:

| Offset | Field |
|---:|---|
| 0 | `data` pointer |
| 4 | `data_size` |
| 8 | `reserved1` |
| 12 | `key_id` pointer |
| 16 | `key_id_size` |
| 20 | `iv` pointer |
| 24 | `iv_size` |
| 28 | `subsamples` pointer |
| 32 | `num_subsamples` |
| 36 | padding for 8-byte timestamp |
| 40 | `timestamp` (int64) |
| 48 | `reserved2` |
| 52 | `reserved3` |
| 56 | `is_video` (webOS extension) |

The padded layout is important: a compact buffer without the alignment fields
places `timestamp` and `is_video` at the wrong offsets. The implementation
asserts the offsets at compile time for 32-bit builds.

For v8 Video decryption, `is_video=1` asks the module to leave the video
sample encrypted and append secure-pipeline metadata. With `is_video=0` (the
audio path) the module returns clear bytes. Widevine v8 audio therefore
returns clear samples from `Decrypt`, while video returns a secure-pipeline
packet. For PlayReady v7 slimvine always passes `is_video=0` (see below).

### V2 input layout (v10 and v11)

On 32-bit ARM `InputBufferV2` is 64 bytes:

| Offset | Field |
|---:|---|
| 0 | `data` pointer |
| 4 | `data_size` |
| 8 | `encryption_scheme` (0 unencrypted, 1 cenc, 2 cbcs) |
| 12 | `key_id` pointer |
| 16 | `key_id_size` |
| 20 | padding |
| 24 | `iv` pointer |
| 28 | `iv_size` |
| 32 | padding |
| 36 | `subsamples` pointer |
| 40 | `num_subsamples` |
| 44 | padding |
| 48 | `pattern.crypt_byte_block` |
| 52 | `pattern.skip_byte_block` |
| 56 | `timestamp` (int64) |

The v8 adapter converts v2 input to the legacy padded layout, copies up to
16 IV bytes into a local zero-padded IV buffer and sets `is_video` from the
requested stream type. cbcs is rejected at the adapter because webOS 4
Widevine v8 cannot decrypt it.

## Secure-pipeline output and PlayReady clear output

Widevine v8 `Decrypt` output is consumed differently depending on the
stream:

- **Video:** the decrypted block is a secure-pipeline packet. The TV decoder
  pipeline (Starfish in `atlvdec`) receives the sample with
  `option.drm.type = "WIDEVINE_MODULAR"` and `option.externalStreamingInfo.svpVersion = 30`.
  The metadata format is version 30 on webOS 4 / v8 and version 40 with newer
  WebOS Widevine wrappers. `svpVersion` belongs in
  `externalStreamingInfo`, not at the top level of the Load payload.
- **Audio:** v8 has no secure-pipeline path for audio; `Decrypt` returns clear
  bytes with `is_video=0` and the normal audio pipeline handles them.

PlayReady v7 can produce secure-pipeline metadata when `is_video=1`, but that
metadata embeds a `DRM_DECRYPT_CONTEXT` whose cipher/decrypt pointer is valid
only inside the process that created the CDM instance. The decoder pipeline
runs in a separate `atlvdec` process, where the PlayReady decryptor plugin
cannot clone that process-local context. slimvine therefore calls PlayReady
`Decrypt` with `is_video=0` for both audio and video, obtains clear H.264/AAC
samples in the app process, and advertises `ATL_DRM_OUTPUT_CLEAR` with no
`ATL_DRM_CAP_SECURE_PIPELINE` flag. This is a deliberate functional
limitation, not a secure-output claim. See `docs/playready.md`.

## Host behaviour implemented by slimvine

- **Storage root:** `ATL_DRM_STORAGE_DIR`, then `SLIMVINE_CDM_DIR`, otherwise
  `/tmp/slimvine-cdm`. Each key system gets its own subdirectory created with
  mode 0700. PlayReady also gets a private `HOME` under the storage root if
  the app's current `HOME` is not writable.
- **Storage ID:** `RequestStorageId` is answered with an empty ID. A generated
  storage ID makes the v8 Widevine module treat the app as a new,
  unprovisioned origin in this environment.
- **File I/O:** v8+ `FileIO` names are sanitized to
  `[A-Za-z0-9._-]`; reads return empty success for missing files; writes use
  a temporary file and rename; an empty write unlinks the file. All callbacks
  are delivered asynchronously on the task thread. v7 gets no `FileIO`
  object.
- **Output protection:** `QueryOutputProtectionStatus` reports
  `kQuerySucceeded`, `kLinkTypeInternal` and `kProtectionHDCP`. This models
  the built-in panel and does not inspect external HDMI/HDCP state. Real
  external-link HDCP enforcement is a known gap.
- **Platform challenge:** an empty challenge response is returned; there is
  no platform certificate provider in this integration.
- **Metrics:** `ReportMetrics` is accepted and ignored.
- **Key status:** module key statuses are mapped to slimvine's stable key
  states (`usable`, `expired`, `released`, `output restricted`,
  `output downscaled`, `pending`, `internal error`). Usable key IDs are
  tracked so a clear lead-in sample without its own key ID can use the first
  usable key of the stream.
- **Decryption request timestamp:** the secure-pipeline metadata contract uses
  a fixed zero timestamp in the input record; presentation timestamps are
  tracked by the decoder pipeline and app.
- **IV:** input records always carry a 16-byte, zero-padded IV buffer; the
  sample's IV bytes are copied into it.
- **cbcs:** rejected by the webOS 4 Widevine v8 adapter and by the common
  provider sample path; only CENC/AES-CTR is advertised.
