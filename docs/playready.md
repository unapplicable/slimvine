# PlayReady backend

`native/playready/` builds the PlayReady provider `slimvine-pr.so` and its
isolated probe `slimvine-pr-probe`. It is a separate provider shared object
with the same `atl_drm_provider` ABI as Widevine, but only answers the
PlayReady UUID and only links the common runtime plus the PlayReady backend.

## Module and adapter

The TV provides `/usr/lib/libplayreadycdmadapter.so`, a webOS CDM interface 7
adapter:

- init symbol `InitializeCdmModule`;
- `CreateCdmInstance(7, "com.microsoft.playready", ...)`;
- v7 method table where `CreateSessionAndGenerateRequest` takes an init-data
  type string (`"cenc"`, `"keyids"`, `"webm"`) rather than an enum;
- padded legacy input buffer layout with webOS `is_video` field at offset 56;
- host interface 7 (`Host_7`) with legacy session message arguments and
  string-based error enum.

`slimvine` wraps v7 behind the common `Module11` interface. The wrapper maps
init-data enums to strings, translates the v2 input buffer into the legacy
padded layout, copies and zero-pads IVs to 16 bytes, and passes v7 decrypted
blocks through the shared `Buffer`/`DecryptedBlock` vtable layout.

`CreateFileIO` is disabled for the v7 module. PlayReady persists its licence
store directly under `$HOME/.mediadrm/playready`. If the app's current `HOME`
is missing or not writable, the backend creates a private
`<ATL_DRM_STORAGE_DIR>/home/.mediadrm/playready` and switches `HOME` to it
before module creation.

## Licence flow

1. Media3 supplies the PSSH/PRO init data through `get_key_request_fn`.
2. The adapter's `CreateSessionAndGenerateRequest` generates the PlayReady
   `AcquireLicense` SOAP challenge.
3. The provider returns the challenge as the MediaDrm key request.
4. Media3 sends it to the licence server; `provide_key_response_fn` passes
   the response to `UpdateSession`.
5. The adapter runs its licence acquisition and `Drm_Reader_Bind` path. The
   SmoothStreaming test licence response was 1248 bytes and produced usable
   keys.
6. Samples are decrypted with `Decrypt`. The test stream played H.264 + AAC
   and switched 368x208 -> 1280x720 at 48 FRAMEREADY/10 s with 0 errors.

The module is initialized with `Initialize(true, true, true)`: distinctive
identifier allowed (the platform challenge carries the device certificate),
persistent state allowed (the licence store), hardware-secure codecs
requested. The v7 adapter has no `Initialize` call of its own; readiness is
reported immediately.

## Why PlayReady video is clear output

With PlayReady's webOS extension `is_video=1`, the module returns secure
pipeline metadata containing a `DRM_DECRYPT_CONTEXT`. That structure contains
a pointer to a cipher/decrypt context living in the app process that created
the CDM instance. The TV decoder pipeline's PlayReady decryptor plugin runs
inside the separate `atlvdec` helper process and cannot clone or dereference
that app-process pointer. Passing it across the process boundary either fails
the clone or crashes the helper.

`slimvine` therefore calls PlayReady `Decrypt` with `is_video=0` for both
audio and video. The adapter returns clear H.264/AAC samples to the app,
reports `ATL_DRM_OUTPUT_CLEAR`, and does not set
`ATL_DRM_CAP_SECURE_PIPELINE`. ATL then uses the normal hardware decoder path
without a DRM descriptor. This means:

- playback works for streams whose licence/output policy permits clear
  output on this device;
- it is **not** equivalent to Widevine L1 secure-pipeline playback;
- services requiring opaque/HDCP-protected decoded frames may refuse or
  revoke the licence;
- the provider still reports L1/max 5 from the TV adapter's security
  capability, which is a policy question to revisit before treating PlayReady
  as a production secure backend.

Solving secure PlayReady SVP output requires changing the process
architecture, not just the CDM bridge: either co-locate PlayReady
decryption/CDM with the media pipeline, move the pipeline into the app
process, or introduce a service/broker that owns and uses the CDM decrypt
context without crossing a process boundary.

## Capabilities

| Field | Value |
|---|---|
| Provider name | `slimvine-pr` |
| Key system | `com.microsoft.playready` |
| Android UUID | `9a04f079-9840-4286-ab92-e65be0885f95` |
| Security level reported | `L1`, max level 5 (see policy caveat above) |
| DRM type | `PLAYREADY` |
| SVP version reported | 30 |
| Flags | none (`ATL_DRM_OUTPUT_CLEAR`) |
| Algorithms | `AESCTR` |
| Priority | 9 |

## Verification context

The PlayReady backend was verified on LG 65SM9010PLA, webOS 4.10.2 with the
Media3 Demo sample `SmoothStreaming / Super speed (MP4, H264, PlayReady)`:

- PlayReady CDM v7 created from `libplayreadycdmadapter.so`;
- `AcquireLicense` request accepted with a 1248-byte licence;
- clear-output H.264 + AAC decryption;
- hardware decoder presented frames, first resolution 368x208 then
  1280x720;
- 48 FRAMEREADY/10 s, 0 errors;
- HDS file present under the private PlayReady home.

The split, size-optimized `slimvine-pr.so` (145,748 bytes) and
`slimvine-pr-probe` artifacts were also verified on the TV through the stock
manager launcher with `active.conf` pointing at the split plugins:
`SmoothStreaming / Super speed (MP4, H264, PlayReady)` and a second
SmoothStreaming title (`Tears of Steel`, Microsoft PlayReady test stream)
both showed provider `slimvine-pr`, licence accepted (6634 / 6610-byte
requests), first frame, 48 FRAMEREADY/10 s and 0 playback errors. See
`docs/test-matrix.md`.
