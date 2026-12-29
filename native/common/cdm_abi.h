/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Minimal ABI declarations for the TV CDM modules used through their C++
 * interfaces. The layout mirrors the webOS module ABIs documented in
 * docs/cdm-abi.md. Only the entries needed by slimvine are declared, but the
 * complete vtable order of every supported interface is preserved.
 */
#ifndef SLIMVINE_CDM_ABI_H
#define SLIMVINE_CDM_ABI_H

#include <stddef.h>
#include <stdint.h>

namespace slimvine {
namespace cdm {

enum Status : uint32_t {
    kSuccess = 0,
    kNeedMoreData = 1,
    kNoKey = 2,
    kInitializationError = 3,
    kDecryptError = 4,
    kDecodeError = 5,
    kDeferredInitialization = 6,
};

enum Error7 : int32_t {
    kNotSupportedError7 = 9,
    kInvalidStateError7 = 11,
    kInvalidAccessError7 = 15,
    kQuotaExceededError7 = 22,
    kUnknownError7 = 30,
    kClientError7 = 100,
    kOutputError7 = 101,
};

enum Error8 : uint32_t {
    kNotSupportedError8 = 9,
    kInvalidStateError8 = 11,
    kInvalidAccessError8 = 15,
    kQuotaExceededError8 = 22,
    kUnknownError8 = 30,
    kClientError8 = 100,
    kOutputError8 = 101,
};

enum class Exception : uint32_t {
    kTypeError = 0,
    kNotSupportedError = 1,
    kInvalidStateError = 2,
    kQuotaExceededError = 3,
};

enum class EncryptionScheme : uint32_t {
    kUnencrypted = 0,
    kCenc = 1,
    kCbcs = 2,
};

using Time = double;

struct Pattern {
    uint32_t crypt_byte_block;
    uint32_t skip_byte_block;
};

struct SubsampleEntry {
    uint32_t clear_bytes;
    uint32_t cipher_bytes;
};

/* Padded input record used by interface versions 7 and 8 on webOS. */
struct InputBufferLegacy {
    const uint8_t *data;
    uint32_t data_size;
    uint32_t reserved1;

    const uint8_t *key_id;
    uint32_t key_id_size;

    const uint8_t *iv;
    uint32_t iv_size;

    const SubsampleEntry *subsamples;
    uint32_t num_subsamples;

    int64_t timestamp;
    uint32_t reserved2;
    uint32_t reserved3;
    uint32_t is_video;
};

static_assert(sizeof(void *) != 4 || (offsetof(InputBufferLegacy, key_id) == 12 &&
                                     offsetof(InputBufferLegacy, timestamp) == 40 &&
                                     offsetof(InputBufferLegacy, is_video) == 56),
              "legacy input buffer layout");

struct InputBufferV2 {
    const uint8_t *data;
    uint32_t data_size;
    EncryptionScheme encryption_scheme;

    const uint8_t *key_id;
    uint32_t key_id_size;
    uint32_t pad1;

    const uint8_t *iv;
    uint32_t iv_size;
    uint32_t pad2;

    const SubsampleEntry *subsamples;
    uint32_t num_subsamples;
    uint32_t pad3;

    Pattern pattern;
    int64_t timestamp;
};

static_assert(sizeof(void *) != 4 || sizeof(InputBufferV2) == 64, "v2 input buffer size");

enum AudioCodec : uint32_t {
    kUnknownAudioCodec = 0,
    kCodecVorbis = 1,
    kCodecAac = 2,
};

enum AudioFormat : uint32_t {
    kUnknownAudioFormat = 0,
    kAudioFormatU8 = 1,
    kAudioFormatS16 = 2,
    kAudioFormatS32 = 3,
    kAudioFormatF32 = 4,
    kAudioFormatPlanarS16 = 5,
    kAudioFormatPlanarF32 = 6,
};

enum VideoFormat : uint32_t {
    kUnknownVideoFormat = 0,
    kYv12 = 1,
    kI420 = 2,
};

struct Size {
    int32_t width;
    int32_t height;
};

struct AudioDecoderConfigLegacy {
    AudioCodec codec;
    int32_t channel_count;
    int32_t bits_per_channel;
    int32_t samples_per_second;
    uint8_t *extra_data;
    uint32_t extra_data_size;
};

struct AudioDecoderConfigV2 {
    AudioCodec codec;
    int32_t channel_count;
    int32_t bits_per_channel;
    int32_t samples_per_second;
    uint8_t *extra_data;
    uint32_t extra_data_size;
    EncryptionScheme encryption_scheme;
};

struct VideoDecoderConfigLegacy {
    uint32_t codec;
    uint32_t profile;
    VideoFormat format;
    Size coded_size;
    uint8_t *extra_data;
    uint32_t extra_data_size;
};

struct VideoDecoderConfigV2 {
    uint32_t codec;
    uint32_t profile;
    VideoFormat format;
    uint32_t pad;
    Size coded_size;
    uint8_t *extra_data;
    uint32_t extra_data_size;
    EncryptionScheme encryption_scheme;
};

enum StreamType : uint32_t {
    kStreamTypeAudio = 0,
    kStreamTypeVideo = 1,
};

struct PlatformChallengeResponse {
    const uint8_t *signed_data;
    uint32_t signed_data_length;
    const uint8_t *signed_data_signature;
    uint32_t signed_data_signature_length;
    const uint8_t *platform_key_certificate;
    uint32_t platform_key_certificate_length;
};

enum KeyStatus : uint32_t {
    kUsable = 0,
    kInternalError = 1,
    kExpired = 2,
    kOutputRestricted = 3,
    kOutputDownscaled = 4,
    kStatusPending = 5,
    kReleased = 6,
};

struct KeyInformation {
    const uint8_t *key_id;
    uint32_t key_id_size;
    KeyStatus status;
    uint32_t system_code;
};

enum QueryResult : uint32_t {
    kQuerySucceeded = 0,
    kQueryFailed = 1,
};

enum OutputLink : uint32_t {
    kLinkTypeNone = 0,
    kLinkTypeUnknown = 1u << 0,
    kLinkTypeInternal = 1u << 1,
    kLinkTypeHDMI = 1u << 3,
};

enum OutputProtection : uint32_t {
    kProtectionNone = 0,
    kProtectionHDCP = 1u << 0,
};

enum InitDataType : uint32_t {
    kCenc = 0,
    kKeyIds = 1,
    kWebM = 2,
};

enum SessionType : uint32_t {
    kTemporary = 0,
    kPersistentLicense = 1,
    kPersistentKeyRelease = 2,
};

enum MessageType : uint32_t {
    kLicenseRequest = 0,
    kLicenseRenewal = 1,
    kLicenseRelease = 2,
    kIndividualizationRequest = 3,
};

enum HdcpVersion : uint32_t {
    kHdcpVersionNone = 0,
    kHdcpVersion1_0 = 1,
    kHdcpVersion1_1 = 2,
    kHdcpVersion1_2 = 3,
    kHdcpVersion1_3 = 4,
    kHdcpVersion1_4 = 5,
    kHdcpVersion2_0 = 6,
    kHdcpVersion2_1 = 7,
    kHdcpVersion2_2 = 8,
    kHdcpVersion2_3 = 9,
};

struct Policy {
    HdcpVersion min_hdcp_version;
};

enum MetricName : uint32_t {
    kSdkVersion = 0,
    kCertificateSerialNumber = 1,
    kDecoderBypassBlockCount = 2,
};

class Buffer {
public:
    virtual void Destroy() = 0;
    virtual uint32_t Capacity() const = 0;
    virtual uint8_t *Data() = 0;
    virtual void SetSize(uint32_t size) = 0;
    virtual uint32_t Size() const = 0;

protected:
    Buffer() {}
    virtual ~Buffer() {}
};

class DecryptedBlock {
public:
    virtual void SetDecryptedBuffer(Buffer *buffer) = 0;
    virtual Buffer *DecryptedBuffer() = 0;
    virtual void SetTimestamp(int64_t timestamp) = 0;
    virtual int64_t Timestamp() const = 0;

protected:
    DecryptedBlock() {}
    virtual ~DecryptedBlock() {}
};

class FileIO;
class FileIOClient;
class VideoFrame;
class AudioFrames;

class FileIO {
public:
    virtual void Open(const char *file_name, uint32_t file_name_size) = 0;
    virtual void Read() = 0;
    virtual void Write(const uint8_t *data, uint32_t data_size) = 0;
    virtual void Close() = 0;

protected:
    FileIO() {}
    virtual ~FileIO() {}
};

class FileIOClient {
public:
    enum class Status : uint32_t {
        kSuccess = 0,
        kInUse = 1,
        kError = 2,
    };

    virtual void OnOpenComplete(Status status) = 0;
    virtual void OnReadComplete(Status status, const uint8_t *data, uint32_t data_size) = 0;
    virtual void OnWriteComplete(Status status) = 0;

protected:
    FileIOClient() {}
    virtual ~FileIOClient() {}
};

class Host7 {
public:
    static const int kVersion = 7;
    virtual Buffer *Allocate(uint32_t capacity) = 0;
    virtual void SetTimer(int64_t delay_ms, void *context) = 0;
    virtual Time GetCurrentWallTime() = 0;
    virtual void OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                            uint32_t session_id_size) = 0;
    virtual void OnResolvePromise(uint32_t promise_id) = 0;
    virtual void OnRejectPromise(uint32_t promise_id, Error7 error, uint32_t system_code,
                                 const char *error_message, uint32_t error_message_size) = 0;
    virtual void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                                  MessageType message_type, const char *message,
                                  uint32_t message_size, const char *legacy_destination_url,
                                  uint32_t legacy_destination_url_length) = 0;
    virtual void OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                                     bool has_additional_usable_key,
                                     const KeyInformation *keys_info,
                                     uint32_t keys_info_count) = 0;
    virtual void OnExpirationChange(const char *session_id, uint32_t session_id_size,
                                    Time new_expiry_time) = 0;
    virtual void OnSessionClosed(const char *session_id, uint32_t session_id_size) = 0;
    virtual void OnLegacySessionError(const char *session_id, uint32_t session_id_length,
                                      Error7 error, uint32_t system_code,
                                      const char *error_message,
                                      uint32_t error_message_length) = 0;
    virtual void SendPlatformChallenge(const char *service_id, uint32_t service_id_size,
                                       const char *challenge, uint32_t challenge_size) = 0;
    virtual void EnableOutputProtection(uint32_t desired_protection_mask) = 0;
    virtual void QueryOutputProtectionStatus() = 0;
    virtual void OnDeferredInitializationDone(StreamType stream_type, Status decoder_status) = 0;
    virtual FileIO *CreateFileIO(FileIOClient *client) = 0;

protected:
    Host7() {}
    virtual ~Host7() {}
};

class Host8 {
public:
    static const int kVersion = 8;
    virtual Buffer *Allocate(uint32_t capacity) = 0;
    virtual void SetTimer(int64_t delay_ms, void *context) = 0;
    virtual Time GetCurrentWallTime() = 0;
    virtual void OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                            uint32_t session_id_size) = 0;
    virtual void OnResolvePromise(uint32_t promise_id) = 0;
    virtual void OnRejectPromise(uint32_t promise_id, Error8 error, uint32_t system_code,
                                 const char *error_message, uint32_t error_message_size) = 0;
    virtual void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                                  MessageType message_type, const char *message,
                                  uint32_t message_size, const char *legacy_destination_url,
                                  uint32_t legacy_destination_url_length) = 0;
    virtual void OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                                     bool has_additional_usable_key,
                                     const KeyInformation *keys_info,
                                     uint32_t keys_info_count) = 0;
    virtual void OnExpirationChange(const char *session_id, uint32_t session_id_size,
                                    Time new_expiry_time) = 0;
    virtual void OnSessionClosed(const char *session_id, uint32_t session_id_size) = 0;
    virtual void OnLegacySessionError(const char *session_id, uint32_t session_id_length,
                                      Error8 error, uint32_t system_code,
                                      const char *error_message,
                                      uint32_t error_message_length) = 0;
    virtual void SendPlatformChallenge(const char *service_id, uint32_t service_id_size,
                                       const char *challenge, uint32_t challenge_size) = 0;
    virtual void EnableOutputProtection(uint32_t desired_protection_mask) = 0;
    virtual void QueryOutputProtectionStatus() = 0;
    virtual void OnDeferredInitializationDone(StreamType stream_type, Status decoder_status) = 0;
    virtual FileIO *CreateFileIO(FileIOClient *client) = 0;

protected:
    Host8() {}
    virtual ~Host8() {}
};

class Host10 {
public:
    static const int kVersion = 10;
    virtual Buffer *Allocate(uint32_t capacity) = 0;
    virtual void SetTimer(int64_t delay_ms, void *context) = 0;
    virtual Time GetCurrentWallTime() = 0;
    virtual void OnInitialized(bool success) = 0;
    virtual void OnResolveKeyStatusPromise(uint32_t promise_id, KeyStatus key_status) = 0;
    virtual void OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                            uint32_t session_id_size) = 0;
    virtual void OnResolvePromise(uint32_t promise_id) = 0;
    virtual void OnRejectPromise(uint32_t promise_id, Exception exception, uint32_t system_code,
                                 const char *error_message, uint32_t error_message_size) = 0;
    virtual void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                                  MessageType message_type, const char *message,
                                  uint32_t message_size) = 0;
    virtual void OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                                     bool has_additional_usable_key,
                                     const KeyInformation *keys_info,
                                     uint32_t keys_info_count) = 0;
    virtual void OnExpirationChange(const char *session_id, uint32_t session_id_size,
                                    Time new_expiry_time) = 0;
    virtual void OnSessionClosed(const char *session_id, uint32_t session_id_size) = 0;
    virtual void SendPlatformChallenge(const char *service_id, uint32_t service_id_size,
                                       const char *challenge, uint32_t challenge_size) = 0;
    virtual void EnableOutputProtection(uint32_t desired_protection_mask) = 0;
    virtual void QueryOutputProtectionStatus() = 0;
    virtual void OnDeferredInitializationDone(StreamType stream_type, Status decoder_status) = 0;
    virtual FileIO *CreateFileIO(FileIOClient *client) = 0;
    virtual void RequestStorageId(uint32_t version) = 0;

protected:
    Host10() {}
    virtual ~Host10() {}
};

class Host11 {
public:
    static const int kVersion = 11;
    virtual Buffer *Allocate(uint32_t capacity) = 0;
    virtual void SetTimer(int64_t delay_ms, void *context) = 0;
    virtual Time GetCurrentWallTime() = 0;
    virtual void OnInitialized(bool success) = 0;
    virtual void OnResolveKeyStatusPromise(uint32_t promise_id, KeyStatus key_status) = 0;
    virtual void OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                            uint32_t session_id_size) = 0;
    virtual void OnResolvePromise(uint32_t promise_id) = 0;
    virtual void OnRejectPromise(uint32_t promise_id, Exception exception, uint32_t system_code,
                                 const char *error_message, uint32_t error_message_size) = 0;
    virtual void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                                  MessageType message_type, const char *message,
                                  uint32_t message_size) = 0;
    virtual void OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                                     bool has_additional_usable_key,
                                     const KeyInformation *keys_info,
                                     uint32_t keys_info_count) = 0;
    virtual void OnExpirationChange(const char *session_id, uint32_t session_id_size,
                                    Time new_expiry_time) = 0;
    virtual void OnSessionClosed(const char *session_id, uint32_t session_id_size) = 0;
    virtual void SendPlatformChallenge(const char *service_id, uint32_t service_id_size,
                                       const char *challenge, uint32_t challenge_size) = 0;
    virtual void EnableOutputProtection(uint32_t desired_protection_mask) = 0;
    virtual void QueryOutputProtectionStatus() = 0;
    virtual void OnDeferredInitializationDone(StreamType stream_type, Status decoder_status) = 0;
    virtual FileIO *CreateFileIO(FileIOClient *client) = 0;
    virtual void RequestStorageId(uint32_t version) = 0;
    virtual void ReportMetrics(MetricName metric_name, uint64_t value) = 0;

protected:
    Host11() {}
    virtual ~Host11() {}
};

class Module7 {
public:
    static const int kVersion = 7;
    virtual void SetServerCertificate(uint32_t promise_id,
                                      const uint8_t *server_certificate_data,
                                      uint32_t server_certificate_data_size) = 0;
    virtual void CreateSessionAndGenerateRequest(uint32_t promise_id,
                                                 SessionType session_type,
                                                 const char *init_data_type,
                                                 uint32_t init_data_type_size,
                                                 const uint8_t *init_data,
                                                 uint32_t init_data_size) = 0;
    virtual void LoadSession(uint32_t promise_id, SessionType session_type,
                             const char *session_id, uint32_t session_id_size) = 0;
    virtual void UpdateSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size, const uint8_t *response,
                               uint32_t response_size) = 0;
    virtual void CloseSession(uint32_t promise_id, const char *session_id,
                              uint32_t session_id_size) = 0;
    virtual void RemoveSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size) = 0;
    virtual void TimerExpired(void *context) = 0;
    virtual Status Decrypt(const InputBufferLegacy &encrypted_buffer,
                           DecryptedBlock *decrypted_buffer) = 0;
    virtual Status InitializeAudioDecoder(const AudioDecoderConfigLegacy &config) = 0;
    virtual Status InitializeVideoDecoder(const VideoDecoderConfigLegacy &config) = 0;
    virtual void DeinitializeDecoder(StreamType decoder_type) = 0;
    virtual void ResetDecoder(StreamType decoder_type) = 0;
    virtual Status DecryptAndDecodeFrame(const InputBufferLegacy &encrypted_buffer,
                                         VideoFrame *video_frame) = 0;
    virtual Status DecryptAndDecodeSamples(const InputBufferLegacy &encrypted_buffer,
                                           AudioFrames *audio_frames) = 0;
    virtual void OnPlatformChallengeResponse(const PlatformChallengeResponse &response) = 0;
    virtual void OnQueryOutputProtectionStatus(QueryResult result, uint32_t link_mask,
                                               uint32_t protection_mask) = 0;
    virtual void Destroy() = 0;

protected:
    Module7() {}
    virtual ~Module7() {}
};

class Module8 {
public:
    static const int kVersion = 8;
    virtual void Initialize(bool allow_distinctive_identifier,
                            bool allow_persistent_state) = 0;
    virtual void SetServerCertificate(uint32_t promise_id,
                                      const uint8_t *server_certificate_data,
                                      uint32_t server_certificate_data_size) = 0;
    virtual void CreateSessionAndGenerateRequest(uint32_t promise_id,
                                                 SessionType session_type,
                                                 InitDataType init_data_type,
                                                 const uint8_t *init_data,
                                                 uint32_t init_data_size) = 0;
    virtual void LoadSession(uint32_t promise_id, SessionType session_type,
                             const char *session_id, uint32_t session_id_size) = 0;
    virtual void UpdateSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size, const uint8_t *response,
                               uint32_t response_size) = 0;
    virtual void CloseSession(uint32_t promise_id, const char *session_id,
                              uint32_t session_id_size) = 0;
    virtual void RemoveSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size) = 0;
    virtual void TimerExpired(void *context) = 0;
    virtual Status Decrypt(const InputBufferLegacy &encrypted_buffer,
                           DecryptedBlock *decrypted_buffer) = 0;
    virtual void WebosReserved1() = 0;
    virtual Status InitializeAudioDecoder(const AudioDecoderConfigLegacy &config) = 0;
    virtual Status InitializeVideoDecoder(const VideoDecoderConfigLegacy &config) = 0;
    virtual void DeinitializeDecoder(StreamType decoder_type) = 0;
    virtual void ResetDecoder(StreamType decoder_type) = 0;
    virtual Status DecryptAndDecodeFrame(const InputBufferLegacy &encrypted_buffer,
                                         VideoFrame *video_frame) = 0;
    virtual Status DecryptAndDecodeSamples(const InputBufferLegacy &encrypted_buffer,
                                           AudioFrames *audio_frames) = 0;
    virtual void OnPlatformChallengeResponse(const PlatformChallengeResponse &response) = 0;
    virtual void OnQueryOutputProtectionStatus(QueryResult result, uint32_t link_mask,
                                               uint32_t protection_mask) = 0;
    virtual void WebosReserved2() = 0;
    virtual void Destroy() = 0;

protected:
    Module8() {}
    virtual ~Module8() {}
};

/* Versions 10 and 11 share this table; version 10 is also called through it. */
class Module11 {
public:
    static const int kVersion = 11;
    virtual void Initialize(bool allow_distinctive_identifier,
                            bool allow_persistent_state,
                            bool use_hw_secure_codecs) = 0;
    virtual void GetStatusForPolicy(uint32_t promise_id, const Policy &policy) = 0;
    virtual void SetServerCertificate(uint32_t promise_id,
                                      const uint8_t *server_certificate_data,
                                      uint32_t server_certificate_data_size) = 0;
    virtual void CreateSessionAndGenerateRequest(uint32_t promise_id,
                                                 SessionType session_type,
                                                 InitDataType init_data_type,
                                                 const uint8_t *init_data,
                                                 uint32_t init_data_size) = 0;
    virtual void LoadSession(uint32_t promise_id, SessionType session_type,
                             const char *session_id, uint32_t session_id_size) = 0;
    virtual void UpdateSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size, const uint8_t *response,
                               uint32_t response_size) = 0;
    virtual void CloseSession(uint32_t promise_id, const char *session_id,
                              uint32_t session_id_size) = 0;
    virtual void RemoveSession(uint32_t promise_id, const char *session_id,
                               uint32_t session_id_size) = 0;
    virtual void TimerExpired(void *context) = 0;
    virtual Status Decrypt(const InputBufferV2 &encrypted_buffer,
                           DecryptedBlock *decrypted_buffer,
                           StreamType stream_type) = 0;
    virtual Status InitializeAudioDecoder(const AudioDecoderConfigV2 &config) = 0;
    virtual Status InitializeVideoDecoder(const VideoDecoderConfigV2 &config) = 0;
    virtual void DeinitializeDecoder(StreamType decoder_type) = 0;
    virtual void ResetDecoder(StreamType decoder_type) = 0;
    virtual Status DecryptAndDecodeFrame(const InputBufferV2 &encrypted_buffer,
                                         VideoFrame *video_frame) = 0;
    virtual Status DecryptAndDecodeSamples(const InputBufferV2 &encrypted_buffer,
                                           AudioFrames *audio_frames) = 0;
    virtual void OnPlatformChallengeResponse(const PlatformChallengeResponse &response) = 0;
    virtual void OnQueryOutputProtectionStatus(QueryResult result, uint32_t link_mask,
                                               uint32_t protection_mask) = 0;
    virtual void OnStorageId(uint32_t version, const uint8_t *storage_id,
                             uint32_t storage_id_size) = 0;
    virtual void Destroy() = 0;

protected:
    Module11() {}
    virtual ~Module11() {}
};

} // namespace cdm
} // namespace slimvine

extern "C" {
using SlimvineCdmHostFn = void *(*)(int version, void *user);
using SlimvineCdmInitFn = void (*)();
using SlimvineCdmCreateFn = void *(*)(int interface_version, const char *key_system,
                                      uint32_t key_system_size, SlimvineCdmHostFn get_host,
                                      void *user);
using SlimvineCdmVersionFn = const char *(*) ();
}

#endif /* SLIMVINE_CDM_ABI_H */
