/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * PlayReady backend: loads the TV CDM v7 adapter and returns decrypted video
 * and audio as clear bytes (the secure path needs a process-local context that
 * cannot be cloned by the separate decoder process).
 */
#include "cdm_library.h"
#include "cdm_runtime.h"
#include "log.h"
#include "provider_core.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#ifndef SLIMVINE_PR_CDM_LIBRARY
#define SLIMVINE_PR_CDM_LIBRARY "/usr/lib/libplayreadycdmadapter.so"
#endif

namespace slimvine {
namespace {

LibrarySlot g_playready_slot(SLIMVINE_PR_CDM_LIBRARY, "InitializeCdmModule", 7);

void make_dirs(const std::string &path) {
    for (size_t i = 1; i <= path.size(); i++) {
        if (i == path.size() || path[i] == '/') {
            mkdir(path.substr(0, i).c_str(), 0700);
        }
    }
}

class PlayReadyBlock final : public cdm::DecryptedBlock {
public:
    void SetDecryptedBuffer(cdm::Buffer *buffer) override { buffer_ = buffer; }
    cdm::Buffer *DecryptedBuffer() override { return buffer_; }
    void SetTimestamp(int64_t timestamp) override { timestamp_ = timestamp; }
    int64_t Timestamp() const override { return timestamp_; }

    cdm::Buffer *buffer_ = nullptr;
    int64_t timestamp_ = 0;
};

class PlayReadyV7Adapter final : public cdm::Module11 {
public:
    PlayReadyV7Adapter(cdm::Module7 *module, cdm::Host11 *host)
        : module_(module), host_(host) {}

    void Initialize(bool, bool, bool) override { host_->OnInitialized(true); }

    void GetStatusForPolicy(uint32_t promise_id, const cdm::Policy &) override {
        static const char message[] = "GetStatusForPolicy";
        host_->OnRejectPromise(promise_id, cdm::Exception::kNotSupportedError, 0, message,
                               sizeof(message) - 1);
    }

    void SetServerCertificate(uint32_t promise_id, const uint8_t *data, uint32_t size) override {
        module_->SetServerCertificate(promise_id, data, size);
    }

    void CreateSessionAndGenerateRequest(uint32_t promise_id, cdm::SessionType session_type,
                                         cdm::InitDataType init_type, const uint8_t *data,
                                         uint32_t size) override {
        const char *type = init_type == cdm::kKeyIds ? "keyids"
                           : init_type == cdm::kWebM ? "webm"
                                                     : "cenc";
        module_->CreateSessionAndGenerateRequest(promise_id, session_type, type,
                                                 static_cast<uint32_t>(strlen(type)), data,
                                                 size);
    }

    void LoadSession(uint32_t promise_id, cdm::SessionType session_type, const char *session_id,
                     uint32_t session_id_size) override {
        module_->LoadSession(promise_id, session_type, session_id, session_id_size);
    }

    void UpdateSession(uint32_t promise_id, const char *session_id, uint32_t session_id_size,
                       const uint8_t *response, uint32_t response_size) override {
        module_->UpdateSession(promise_id, session_id, session_id_size, response, response_size);
    }

    void CloseSession(uint32_t promise_id, const char *session_id,
                      uint32_t session_id_size) override {
        module_->CloseSession(promise_id, session_id, session_id_size);
    }

    void RemoveSession(uint32_t promise_id, const char *session_id,
                       uint32_t session_id_size) override {
        module_->RemoveSession(promise_id, session_id, session_id_size);
    }

    void TimerExpired(void *context) override { module_->TimerExpired(context); }

    cdm::Status Decrypt(const cdm::InputBufferV2 &input, cdm::DecryptedBlock *decrypted,
                        cdm::StreamType) override {
        cdm::InputBufferLegacy legacy = {};
        legacy.data = input.data;
        legacy.data_size = input.data_size;
        legacy.key_id = input.key_id;
        legacy.key_id_size = input.key_id_size;
        uint8_t iv[16] = {};
        if (input.iv) {
            size_t copy = input.iv_size < sizeof(iv) ? input.iv_size : sizeof(iv);
            memcpy(iv, input.iv, copy);
        }
        legacy.iv = iv;
        legacy.iv_size = sizeof(iv);
        std::vector<cdm::SubsampleEntry> subsamples;
        subsamples.reserve(input.num_subsamples);
        for (uint32_t i = 0; i < input.num_subsamples; i++) {
            cdm::SubsampleEntry entry;
            entry.clear_bytes = input.subsamples[i].clear_bytes;
            entry.cipher_bytes = input.subsamples[i].cipher_bytes;
            subsamples.push_back(entry);
        }
        legacy.subsamples = subsamples.empty() ? nullptr : subsamples.data();
        legacy.num_subsamples = input.num_subsamples;
        legacy.timestamp = input.timestamp;
        /* Clear output: the secure path returns an app-process-only decrypt context. */
        legacy.is_video = 0;

        PlayReadyBlock block;
        cdm::Status status = module_->Decrypt(legacy, &block);
        if (status == cdm::kSuccess && block.buffer_) {
            decrypted->SetDecryptedBuffer(block.buffer_);
            block.buffer_ = nullptr;
        } else if (block.buffer_) {
            block.buffer_->Destroy();
            block.buffer_ = nullptr;
        }
        decrypted->SetTimestamp(block.timestamp_);
        return status;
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
    void OnPlatformChallengeResponse(const cdm::PlatformChallengeResponse &response) override {
        module_->OnPlatformChallengeResponse(response);
    }
    void OnQueryOutputProtectionStatus(cdm::QueryResult result, uint32_t link_mask,
                                       uint32_t protection_mask) override {
        module_->OnQueryOutputProtectionStatus(result, link_mask, protection_mask);
    }
    void OnStorageId(uint32_t, const uint8_t *, uint32_t) override {}
    void Destroy() override {
        module_->Destroy();
        delete this;
    }

private:
    ~PlayReadyV7Adapter() override {}
    cdm::Module7 *module_;
    cdm::Host11 *host_;
};

class PlayReadyBackend final : public ModuleBackend {
public:
    const char *key_system() const override { return "com.microsoft.playready"; }
    const char *drm_type() const override { return "PLAYREADY"; }
    int svp_version() const override { return 30; }
    bool secure_video() const override { return false; }
    bool allow_distinctive_identifier() const override { return true; }
    bool allow_persistent_state() const override { return true; }

    bool available() const override { return g_playready_slot.usable(); }
    void mark_failed() const override { g_playready_slot.mark_failed(); }

    void mark_ready() const override {
        g_playready_slot.mark_ready();
        const char *home = getenv("HOME");
        std::string hds = std::string(home ? home : "") +
                          "/.mediadrm/playready/playready.hds";
        struct stat info;
        if (stat(hds.c_str(), &info) == 0) {
            slimvine_log("[cdm] HDS %s: %lld bytes", hds.c_str(),
                         static_cast<long long>(info.st_size));
        } else {
            slimvine_log("[cdm] HDS %s missing (%s)", hds.c_str(), strerror(errno));
        }
    }

    void prepare_environment(const std::string &storage_root) const override {
        const char *home = getenv("HOME");
        if (!home || !*home || access(home, W_OK) != 0) {
            std::string private_home = storage_root + "/home";
            make_dirs(private_home + "/.mediadrm/playready");
            slimvine_log("[cdm] HOME %s not writable -> %s", home ? home : "-",
                         private_home.c_str());
            setenv("HOME", private_home.c_str(), 1);
        } else {
            make_dirs(std::string(home) + "/.mediadrm/playready");
        }
    }

    cdm::Module11 *create_instance(Runtime &runtime, const std::string &, char *err,
                                   size_t errn) const override {
        if (!g_playready_slot.usable()) {
            if (err && errn) {
                snprintf(err, errn, "PlayReady module not available");
            }
            return nullptr;
        }
        std::string load_error;
        if (!g_playready_slot.load(load_error)) {
            if (err && errn) {
                snprintf(err, errn, "%s", load_error.c_str());
            }
            g_playready_slot.mark_failed();
            return nullptr;
        }
        const char *key_system_name = key_system();
        uint32_t key_system_size = static_cast<uint32_t>(strlen(key_system_name));
        void *raw = g_playready_slot.create(7, key_system_name, key_system_size,
                                            slimvine_cdm_host, &runtime);
        if (!raw) {
            if (err && errn) {
                snprintf(err, errn, "CreateCdmInstance(%s) rejected", key_system_name);
            }
            slimvine_log("[cdm] %s", err && errn ? err : "CreateCdmInstance rejected");
            g_playready_slot.mark_failed();
            return nullptr;
        }
        runtime.set_module_version(7);
        cdm::Host11 *host =
            static_cast<cdm::Host11 *>(runtime.host_interface(cdm::Host11::kVersion));
        return new PlayReadyV7Adapter(static_cast<cdm::Module7 *>(raw), host);
    }
};

const ModuleBackend &playready_backend_ref() { return playready_backend(); }

} // namespace

const ModuleBackend &playready_backend() {
    static PlayReadyBackend backend;
    return backend;
}

#ifdef SLIMVINE_TEST_HOOKS
void playready_test_reset() {
    g_playready_slot.fit.store(0);
    g_playready_slot.tried = g_playready_slot.handle != nullptr;
}
#endif

const ProviderDescriptor &slimvine_provider_descriptor() {
    static const ProviderDescriptor descriptor = {
        "slimvine-pr",
        "9a04f079-9840-4286-ab92-e65be0885f95",
        "com.microsoft.playready",
        "Microsoft",
        "1.0.0.0",
        "slimvine webOS PlayReady (TV CDM, clear output)",
        "AESCTR",
        "9a04f07998404286ab92e65be0885f95",
        9,
        playready_backend_ref,
    };
    return descriptor;
}

} // namespace slimvine
