/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Common CDM runtime: library-independent host callbacks, promise/session
 * handling, file storage, and decode/decrypt dispatch.
 */
#ifndef SLIMVINE_CDM_RUNTIME_H
#define SLIMVINE_CDM_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "cdm_abi.h"

namespace slimvine {

enum KeyState : int {
    kKeyUsable = 0,
    kKeyExpired = 1,
    kKeyReleased = 2,
    kKeyOutputRestricted = 3,
    kKeyOutputRestrictedHdcp22 = 4,
    kKeyOutputDownscaled = 5,
    kKeyPending = 6,
    kKeyInternalError = 7,
};

struct KeyRecord {
    const uint8_t *id;
    uint32_t len;
    int state;
};

struct EventSink {
    void *user = nullptr;
    void (*message)(void *user, const char *sid, int type, const uint8_t *msg, uint32_t len) = nullptr;
    void (*keys)(void *user, const char *sid, const KeyRecord *keys, int count) = nullptr;
    void (*closed)(void *user, const char *sid) = nullptr;
};

struct SampleDescriptor {
    int scheme; /* 0 clear, 1 cenc, 2 cbcs */
    const uint8_t *key_id;
    uint32_t key_id_len;
    const uint8_t *iv;
    uint32_t iv_len;
    const uint32_t *subsamples; /* clear/encrypted length pairs */
    uint32_t subsample_count;
    uint32_t crypt_blocks;
    uint32_t skip_blocks;
    int64_t pts_us;
};

const char *default_storage_root();

class Runtime;

/* Implemented by a provider backend (Widevine or PlayReady). */
class ModuleBackend {
public:
    virtual ~ModuleBackend() {}

    virtual const char *key_system() const = 0;
    virtual const char *drm_type() const = 0;
    virtual int svp_version() const = 0;
    virtual bool secure_video() const = 0;
    virtual bool allow_distinctive_identifier() const = 0;
    virtual bool allow_persistent_state() const = 0;

    virtual bool available() const = 0;
    virtual void mark_failed() const = 0;
    virtual void mark_ready() const = 0;
    virtual void prepare_environment(const std::string &storage_root) const = 0;
    virtual cdm::Module11 *create_instance(Runtime &runtime,
                                           const std::string &storage_root,
                                           char *err, size_t errn) const = 0;
};

extern "C" void *slimvine_cdm_host(int version, void *user);

class Runtime final : public cdm::Host7,
                      public cdm::Host8,
                      public cdm::Host10,
                      public cdm::Host11 {
public:
    static Runtime *open(const ModuleBackend &backend, const EventSink &events,
                         char *err, size_t errn);

    void close();

    const char *key_system() const;
    const char *drm_type() const;
    int svp_version() const;
    bool secure_video() const;

    void *host_interface(int version);
    void set_module_version(int version) { module_version_ = version; }

    int set_certificate(const uint8_t *data, uint32_t size, char *err, size_t errn);
    int create_session(int persistent, const char *init_type, const uint8_t *data,
                       uint32_t size, char *sid, size_t sidn, char *err, size_t errn);
    int load_session(const char *sid, char *err, size_t errn);
    int update_session(const char *sid, const uint8_t *data, uint32_t size,
                       char *err, size_t errn);
    int close_session(const char *sid, char *err, size_t errn);
    int remove_session(const char *sid, char *err, size_t errn);
    int decrypt(int video, const SampleDescriptor &sample, const uint8_t *data,
                uint32_t size, uint8_t **out, uint32_t *out_size);

private:
    Runtime(const ModuleBackend &backend, const EventSink &events);
    ~Runtime() override;

    struct TaskQueue;
    struct FileObject;

    struct Promise {
        bool done = false;
        bool ok = false;
        std::string sid;
        std::string err;
    };

    void settle(uint32_t promise_id, bool ok, const std::string &sid,
                const std::string &err);
    int run_promise(const char *what, const std::function<void(uint32_t)> &start,
                    int timeout_ms, std::string *sid, char *err, size_t errn);
    void handle_message(const char *session_id, uint32_t session_id_size,
                        int message_type, const char *message, uint32_t message_size);
    void reject_promise(uint32_t promise_id, uint32_t kind_code, uint32_t system_code,
                        const char *message, uint32_t message_size, const char *kind);

    /* Host interface overrides. */
    cdm::Buffer *Allocate(uint32_t capacity) override;
    void SetTimer(int64_t delay_ms, void *context) override;
    cdm::Time GetCurrentWallTime() override;
    void OnInitialized(bool success) override;
    void OnResolveKeyStatusPromise(uint32_t promise_id, cdm::KeyStatus key_status) override;
    void OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                    uint32_t session_id_size) override;
    void OnResolvePromise(uint32_t promise_id) override;
    void OnRejectPromise(uint32_t promise_id, cdm::Error7 error, uint32_t system_code,
                         const char *error_message, uint32_t error_message_size) override;
    void OnRejectPromise(uint32_t promise_id, cdm::Error8 error, uint32_t system_code,
                         const char *error_message, uint32_t error_message_size) override;
    void OnRejectPromise(uint32_t promise_id, cdm::Exception exception, uint32_t system_code,
                         const char *error_message, uint32_t error_message_size) override;
    void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                          cdm::MessageType message_type, const char *message,
                          uint32_t message_size, const char *legacy_destination_url,
                          uint32_t legacy_destination_url_length) override;
    void OnSessionMessage(const char *session_id, uint32_t session_id_size,
                          cdm::MessageType message_type, const char *message,
                          uint32_t message_size) override;
    void OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                             bool has_additional_usable_key,
                             const cdm::KeyInformation *keys_info,
                             uint32_t keys_info_count) override;
    void OnExpirationChange(const char *session_id, uint32_t session_id_size,
                            cdm::Time new_expiry_time) override;
    void OnSessionClosed(const char *session_id, uint32_t session_id_size) override;
    void OnLegacySessionError(const char *session_id, uint32_t session_id_length,
                              cdm::Error7 error, uint32_t system_code,
                              const char *error_message,
                              uint32_t error_message_length) override;
    void OnLegacySessionError(const char *session_id, uint32_t session_id_length,
                              cdm::Error8 error, uint32_t system_code,
                              const char *error_message,
                              uint32_t error_message_length) override;
    void SendPlatformChallenge(const char *service_id, uint32_t service_id_size,
                               const char *challenge, uint32_t challenge_size) override;
    void EnableOutputProtection(uint32_t desired_protection_mask) override;
    void QueryOutputProtectionStatus() override;
    void OnDeferredInitializationDone(cdm::StreamType stream_type,
                                      cdm::Status decoder_status) override;
    cdm::FileIO *CreateFileIO(cdm::FileIOClient *client) override;
    void RequestStorageId(uint32_t version) override;
    void ReportMetrics(cdm::MetricName metric_name, uint64_t value) override;

    const ModuleBackend &backend_;
    EventSink events_;
    std::string directory_;
    cdm::Module11 *module_ = nullptr;
    TaskQueue *tasks_ = nullptr;
    int module_version_ = 0;
    bool initialized_ = false;
    bool init_ok_ = false;
    bool closed_ = false;

    std::recursive_mutex call_mutex_;
    std::mutex state_mutex_;
    std::condition_variable state_cv_;
    std::map<uint32_t, Promise> promises_;
    std::set<std::string> sessions_;
    std::vector<std::string> usable_key_ids_;
    std::string last_new_session_id_;
    uint64_t new_session_seq_ = 0;
};

const ModuleBackend &widevine_backend();
const ModuleBackend &playready_backend();

} // namespace slimvine

#endif /* SLIMVINE_CDM_RUNTIME_H */
