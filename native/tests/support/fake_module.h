/* SPDX-License-Identifier: GPL-3.0-or-later
 * In-process fake CDM backend/module for exercising the common runtime and
 * provider core without any platform libraries.
 */
#ifndef SLIMVINE_TEST_FAKE_MODULE_H
#define SLIMVINE_TEST_FAKE_MODULE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "cdm_runtime.h"

using namespace slimvine;

namespace slimvine_test {

struct FakeConfig {
    bool available = true;
    bool create_returns_null = false;
    std::string create_error = "stub create failed";
    bool init_success = true;
    bool call_initialized = true;
    bool resolve_via_key_status = false;
    int reject_kind = 11; /* 7, 8 or 11 */
    bool create_ok = true;
    bool create_empty_promise = false;
    bool create_message_before_resolve = false;
    bool create_empty_session = false;
    std::string session_id = "stub-session";
    std::string key_request = "stub-request";
    bool load_ok = true;
    bool update_ok = true;
    bool emit_usable_key = true;
    bool emit_renewal_on_update = false;
    int renewal_type = 1;
    std::string renewal_data = "stub-renewal";
    bool close_ok = true;
    bool remove_ok = true;
    bool decrypt_has_buffer = true;
    cdm::Status decrypt_status = cdm::kSuccess;
    std::vector<uint8_t> decrypt_output = {'d', 'e', 'c'};
    std::string key_system = "test.system";
    const char *drm_type = "TEST_DRM";
    int svp_version = 30;
    bool secure_video = true;
    bool allow_di = true;
    bool allow_ps = true;
};

struct FakeStats {
    int prepare_environment_calls = 0;
    std::string storage_root;
    int create_instance_calls = 0;
    int mark_failed_calls = 0;
    int mark_ready_calls = 0;
    int destroy_calls = 0;

    int initialize_calls = 0;
    bool last_di = false;
    bool last_ps = false;
    bool last_hw = false;
    int resolve_key_status_calls = 0;
    int set_server_certificate_calls = 0;

    int create_session_calls = 0;
    cdm::SessionType last_session_type = cdm::kTemporary;
    cdm::InitDataType last_init_type = cdm::kCenc;
    std::vector<uint8_t> last_init_data;

    int load_session_calls = 0;
    std::string last_load_sid;
    int update_session_calls = 0;
    std::string last_update_sid;
    std::vector<uint8_t> last_update_data;
    int close_session_calls = 0;
    std::string last_close_sid;
    int remove_session_calls = 0;

    int timer_calls = 0;
    void *last_timer_context = nullptr;

    int decrypt_calls = 0;
    cdm::StreamType last_stream_type = cdm::kStreamTypeAudio;
    cdm::EncryptionScheme last_scheme = cdm::EncryptionScheme::kUnencrypted;
    std::vector<uint8_t> last_key_id;
    std::vector<uint8_t> last_iv;
    uint32_t last_iv_size = 0;
    std::vector<cdm::SubsampleEntry> last_subsamples;
    cdm::Pattern last_pattern = {0, 0};
    int64_t last_timestamp = -1;

    int platform_challenge_calls = 0;
    int query_output_calls = 0;
    cdm::QueryResult last_query_result = cdm::kQuerySucceeded;
    uint32_t last_query_links = 0;
    uint32_t last_query_protection = 0;
    int storage_id_calls = 0;
    uint32_t last_storage_id_version = 0;
    const uint8_t *last_storage_id = nullptr;
    uint32_t last_storage_id_size = 0;
    int report_metrics_calls = 0;
};

class FakeModule final : public cdm::Module11 {
public:
    FakeModule(FakeConfig &config, FakeStats &stats, Runtime &runtime)
        : cfg(config), st(stats), runtime(runtime),
          host11(static_cast<cdm::Host11 *>(runtime.host_interface(11))) {}

    void Initialize(bool di, bool ps, bool hw) override {
        st.initialize_calls++;
        st.last_di = di;
        st.last_ps = ps;
        st.last_hw = hw;
        if (cfg.call_initialized && host11) {
            host11->OnInitialized(cfg.init_success);
        }
    }

    void GetStatusForPolicy(uint32_t, const cdm::Policy &) override {
        st.resolve_key_status_calls++;
    }

    void SetServerCertificate(uint32_t promise_id, const uint8_t *, uint32_t) override {
        st.set_server_certificate_calls++;
        if (cfg.resolve_via_key_status && host11) {
            host11->OnResolveKeyStatusPromise(promise_id, cdm::kUsable);
        } else if (host11) {
            host11->OnResolvePromise(promise_id);
        }
    }

    void CreateSessionAndGenerateRequest(uint32_t promise_id, cdm::SessionType session_type,
                                         cdm::InitDataType init_type, const uint8_t *data,
                                         uint32_t size) override {
        st.create_session_calls++;
        st.last_session_type = session_type;
        st.last_init_type = init_type;
        if (data && size) {
            st.last_init_data.assign(data, data + size);
        } else {
            st.last_init_data.clear();
        }
        if (!cfg.create_ok) {
            reject(promise_id);
            return;
        }
        if (cfg.create_empty_session) {
            resolve_new_session(promise_id, nullptr);
            return;
        }
        if (cfg.create_empty_promise) {
            if (cfg.create_message_before_resolve) {
                send_message(cfg.session_id, cdm::kLicenseRequest, cfg.key_request);
            }
            if (host11) host11->OnResolvePromise(promise_id);
            return;
        }
        resolve_new_session(promise_id, cfg.session_id.c_str());
        if (!cfg.key_request.empty()) {
            send_message(cfg.session_id, cdm::kLicenseRequest, cfg.key_request);
        }
    }

    void LoadSession(uint32_t promise_id, cdm::SessionType, const char *sid,
                     uint32_t sid_size) override {
        st.load_session_calls++;
        st.last_load_sid.assign(sid ? sid : "", sid ? sid_size : 0);
        if (!cfg.load_ok) {
            reject(promise_id);
            return;
        }
        resolve_new_session(promise_id, sid);
    }

    void UpdateSession(uint32_t promise_id, const char *sid, uint32_t sid_size,
                       const uint8_t *data, uint32_t size) override {
        st.update_session_calls++;
        st.last_update_sid.assign(sid ? sid : "", sid ? sid_size : 0);
        if (data && size) {
            st.last_update_data.assign(data, data + size);
        } else {
            st.last_update_data.clear();
        }
        if (!cfg.update_ok) {
            reject(promise_id);
            return;
        }
        if (host11) host11->OnResolvePromise(promise_id);
        if (cfg.emit_usable_key && host11) {
            static const uint8_t usable_key[] = {0xaa, 0xbb, 0xcc, 0xdd};
            cdm::KeyInformation key = {};
            key.key_id = usable_key;
            key.key_id_size = sizeof(usable_key);
            key.status = cdm::kUsable;
            key.system_code = 0;
            host11->OnSessionKeysChange(sid, sid_size, true, &key, 1);
        }
        if (cfg.emit_renewal_on_update) {
            send_message(st.last_update_sid,
                         static_cast<cdm::MessageType>(cfg.renewal_type), cfg.renewal_data);
        }
    }

    void CloseSession(uint32_t promise_id, const char *sid, uint32_t sid_size) override {
        st.close_session_calls++;
        st.last_close_sid.assign(sid ? sid : "", sid ? sid_size : 0);
        if (!cfg.close_ok) {
            reject(promise_id);
            return;
        }
        if (host11) host11->OnResolvePromise(promise_id);
        if (host11) host11->OnSessionClosed(sid, sid_size);
    }

    void RemoveSession(uint32_t promise_id, const char *, uint32_t) override {
        st.remove_session_calls++;
        if (!cfg.remove_ok) {
            reject(promise_id);
            return;
        }
        if (host11) host11->OnResolvePromise(promise_id);
    }

    void TimerExpired(void *context) override {
        st.timer_calls++;
        st.last_timer_context = context;
    }

    cdm::Status Decrypt(const cdm::InputBufferV2 &in, cdm::DecryptedBlock *out,
                        cdm::StreamType stream_type) override {
        st.decrypt_calls++;
        st.last_stream_type = stream_type;
        st.last_scheme = in.encryption_scheme;
        if (in.key_id && in.key_id_size) {
            st.last_key_id.assign(in.key_id, in.key_id + in.key_id_size);
        } else {
            st.last_key_id.clear();
        }
        if (in.iv && in.iv_size) {
            st.last_iv.assign(in.iv, in.iv + in.iv_size);
        } else {
            st.last_iv.clear();
        }
        st.last_iv_size = in.iv_size;
        st.last_subsamples.clear();
        for (uint32_t i = 0; i < in.num_subsamples; i++) {
            cdm::SubsampleEntry entry;
            entry.clear_bytes = in.subsamples[i].clear_bytes;
            entry.cipher_bytes = in.subsamples[i].cipher_bytes;
            st.last_subsamples.push_back(entry);
        }
        st.last_pattern = in.pattern;
        st.last_timestamp = in.timestamp;
        if (cfg.decrypt_status != cdm::kSuccess) {
            return cfg.decrypt_status;
        }
        if (!cfg.decrypt_has_buffer) {
            return cdm::kSuccess;
        }
        uint32_t n = static_cast<uint32_t>(cfg.decrypt_output.size());
        cdm::Buffer *buffer = host11 ? host11->Allocate(n) : nullptr;
        if (!buffer) {
            return cdm::kDecryptError;
        }
        if (n) {
            memcpy(buffer->Data(), cfg.decrypt_output.data(), n);
        }
        buffer->SetSize(n);
        if (out) {
            out->SetDecryptedBuffer(buffer);
            out->SetTimestamp(4242);
        } else {
            buffer->Destroy();
            return cdm::kDecryptError;
        }
        return cdm::kSuccess;
    }

    cdm::Status InitializeAudioDecoder(const cdm::AudioDecoderConfigV2 &) override {
        return cdm::kDecodeError;
    }
    cdm::Status InitializeVideoDecoder(const cdm::VideoDecoderConfigV2 &) override {
        return cdm::kDecodeError;
    }
    void DeinitializeDecoder(cdm::StreamType) override {}
    void ResetDecoder(cdm::StreamType) override {}
    cdm::Status DecryptAndDecodeFrame(const cdm::InputBufferV2 &, cdm::VideoFrame *) override {
        return cdm::kDecodeError;
    }
    cdm::Status DecryptAndDecodeSamples(const cdm::InputBufferV2 &, cdm::AudioFrames *) override {
        return cdm::kDecodeError;
    }
    void OnPlatformChallengeResponse(const cdm::PlatformChallengeResponse &) override {
        st.platform_challenge_calls++;
    }
    void OnQueryOutputProtectionStatus(cdm::QueryResult result, uint32_t link_mask,
                                       uint32_t protection_mask) override {
        st.query_output_calls++;
        st.last_query_result = result;
        st.last_query_links = link_mask;
        st.last_query_protection = protection_mask;
    }
    void OnStorageId(uint32_t version, const uint8_t *storage_id,
                     uint32_t storage_id_size) override {
        st.storage_id_calls++;
        st.last_storage_id_version = version;
        st.last_storage_id = storage_id;
        st.last_storage_id_size = storage_id_size;
    }
    void Destroy() override {
        st.destroy_calls++;
        delete this;
    }

private:
    ~FakeModule() override {}

    void resolve_new_session(uint32_t promise_id, const char *sid) {
        if (!host11) return;
        host11->OnResolveNewSessionPromise(promise_id, sid,
                                           sid ? static_cast<uint32_t>(strlen(sid)) : 0);
    }

    void reject(uint32_t promise_id) {
        static const char msg[] = "fake-rejected";
        if (!host11) return;
        if (cfg.reject_kind == 7) {
            auto *host7 = static_cast<cdm::Host7 *>(runtime.host_interface(7));
            if (host7) host7->OnRejectPromise(promise_id, cdm::kInvalidStateError7, 42, msg,
                                              sizeof(msg) - 1);
        } else if (cfg.reject_kind == 8) {
            auto *host8 = static_cast<cdm::Host8 *>(runtime.host_interface(8));
            if (host8) host8->OnRejectPromise(promise_id, cdm::kInvalidStateError8, 42, msg,
                                              sizeof(msg) - 1);
        } else {
            host11->OnRejectPromise(promise_id, cdm::Exception::kInvalidStateError, 42, msg,
                                    sizeof(msg) - 1);
        }
    }

    void send_message(const std::string &sid, cdm::MessageType type,
                      const std::string &data) {
        if (!host11) return;
        host11->OnSessionMessage(sid.c_str(), static_cast<uint32_t>(sid.size()), type,
                                 data.data(), static_cast<uint32_t>(data.size()));
    }

    FakeConfig &cfg;
    FakeStats &st;
    Runtime &runtime;
    cdm::Host11 *host11;
};

class FakeBackend final : public ModuleBackend {
public:
    FakeBackend(FakeConfig &config, FakeStats &stats) : cfg_(config), st_(stats) {}

    const char *key_system() const override { return cfg_.key_system.c_str(); }
    const char *drm_type() const override { return cfg_.drm_type; }
    int svp_version() const override { return cfg_.svp_version; }
    bool secure_video() const override { return cfg_.secure_video; }
    bool allow_distinctive_identifier() const override { return cfg_.allow_di; }
    bool allow_persistent_state() const override { return cfg_.allow_ps; }
    bool available() const override { return cfg_.available; }
    void mark_failed() const override { st_.mark_failed_calls++; }
    void mark_ready() const override { st_.mark_ready_calls++; }

    void prepare_environment(const std::string &root) const override {
        st_.prepare_environment_calls++;
        st_.storage_root = root;
    }

    cdm::Module11 *create_instance(Runtime &runtime, const std::string &,
                                   char *err, size_t errn) const override {
        st_.create_instance_calls++;
        if (cfg_.create_returns_null) {
            if (err && errn) snprintf(err, errn, "%s", cfg_.create_error.c_str());
            return nullptr;
        }
        return new FakeModule(cfg_, st_, runtime);
    }

private:
    FakeConfig &cfg_;
    FakeStats &st_;
};

} // namespace slimvine_test

#endif
