/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Widevine backend: selects the TV Widevine module (webOS 4 v8 or newer
 * v10/v11), validates the v8 table, and adapts both to the common Module11
 * surface.
 */
#include "cdm_library.h"
#include "cdm_runtime.h"
#include "log.h"
#include "provider_core.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#ifndef SLIMVINE_WV_WRAPPER_LIBRARY
#define SLIMVINE_WV_WRAPPER_LIBRARY "/usr/lib/libwidevine-wrapper.so"
#endif
#ifndef SLIMVINE_WV_V8_LIBRARY
#define SLIMVINE_WV_V8_LIBRARY "/usr/lib/libwvcdm_shared.so"
#endif

namespace slimvine {
namespace {

LibrarySlot g_widevine_slot_newer(SLIMVINE_WV_WRAPPER_LIBRARY, "InitializeCdmModule_10", 11);
LibrarySlot g_widevine_slot_v8(SLIMVINE_WV_V8_LIBRARY, "InitializeCdmModule", 8);
LibrarySlot *g_widevine_slots[] = {&g_widevine_slot_newer, &g_widevine_slot_v8};

LibrarySlot *select_slot() {
    for (LibrarySlot *slot : g_widevine_slots) {
        if (slot->usable()) {
            return slot;
        }
    }
    return g_widevine_slots[0];
}

bool v8_table_matches(void *library, void *module) {
    static const struct {
        int slot;
        const char *symbol;
    } checks[] = {
        {8,
         "_ZN5wvcdm27WvContentDecryptionModule_87DecryptERKN3cdm11InputBufferEPNS1_14DecryptedBlockE"},
        {17,
         "_ZN5wvcdm27WvContentDecryptionModule_829OnQueryOutputProtectionStatusEN3cdm11QueryResultEjj"},
        {19, "_ZN5wvcdm27WvContentDecryptionModule_87DestroyEv"},
    };
    void **table = *reinterpret_cast<void ***>(module);
    for (const auto &check : checks) {
        if (table[check.slot] != dlsym(library, check.symbol)) {
            return false;
        }
    }
    return true;
}

class WidevineV8Adapter final : public cdm::Module11 {
public:
    WidevineV8Adapter(cdm::Module8 *module, cdm::Host11 *host)
        : module_(module), host_(host) {}

    void Initialize(bool allow_distinctive_identifier, bool allow_persistent_state,
                    bool) override {
        module_->Initialize(allow_distinctive_identifier, allow_persistent_state);
        host_->OnInitialized(true);
    }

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
        module_->CreateSessionAndGenerateRequest(promise_id, session_type, init_type, data, size);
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
                        cdm::StreamType stream_type) override {
        if (input.encryption_scheme == cdm::EncryptionScheme::kCbcs) {
            return cdm::kDecryptError;
        }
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
        legacy.subsamples = input.subsamples;
        legacy.num_subsamples = input.num_subsamples;
        legacy.timestamp = input.timestamp;
        legacy.is_video = stream_type == cdm::kStreamTypeVideo ? 1 : 0;
        return module_->Decrypt(legacy, decrypted);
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
    ~WidevineV8Adapter() override {}
    cdm::Module8 *module_;
    cdm::Host11 *host_;
};

class WidevineBackend final : public ModuleBackend {
public:
    const char *key_system() const override { return "com.widevine.alpha"; }
    const char *drm_type() const override { return "WIDEVINE_MODULAR"; }
    int svp_version() const override {
        LibrarySlot *slot = select_slot();
        return slot && slot->max_interface == 8 ? 30 : 40;
    }
    bool secure_video() const override { return true; }
    bool allow_distinctive_identifier() const override { return false; }
    bool allow_persistent_state() const override { return false; }

    bool available() const override {
        LibrarySlot *slot = select_slot();
        return slot && slot->usable();
    }

    void mark_failed() const override {
        LibrarySlot *pending = nullptr;
        for (LibrarySlot *slot : g_widevine_slots) {
            if (slot->handle && slot->fit.load() == 0) {
                pending = slot;
                break;
            }
        }
        if (pending) {
            pending->mark_failed();
        } else {
            select_slot()->mark_failed();
        }
    }

    void mark_ready() const override { select_slot()->mark_ready(); }

    void prepare_environment(const std::string &) const override {}

    cdm::Module11 *create_instance(Runtime &runtime, const std::string &, char *err,
                                   size_t errn) const override {
        LibrarySlot *slot = select_slot();
        if (!slot->usable()) {
            if (err && errn) {
                snprintf(err, errn, "Widevine module not available");
            }
            return nullptr;
        }
        std::string load_error;
        if (!slot->load(load_error)) {
            if (err && errn) {
                snprintf(err, errn, "%s", load_error.c_str());
            }
            slot->mark_failed();
            return nullptr;
        }
        const char *key_system_name = key_system();
        uint32_t key_system_size = static_cast<uint32_t>(strlen(key_system_name));
        void *raw = nullptr;
        int chosen = 0;
        for (int version : {11, 10, 8}) {
            if (version > slot->max_interface) {
                continue;
            }
            void *candidate = slot->create(version, key_system_name, key_system_size,
                                           slimvine_cdm_host, &runtime);
            if (candidate) {
                raw = candidate;
                chosen = version;
                break;
            }
        }
        if (!raw) {
            if (err && errn) {
                snprintf(err, errn, "CreateCdmInstance(%s) rejected", key_system_name);
            }
            slimvine_log("[cdm] %s", err && errn ? err : "CreateCdmInstance rejected");
            slot->mark_failed();
            return nullptr;
        }
        runtime.set_module_version(chosen);
        if (chosen == 8) {
            if (!v8_table_matches(slot->handle, raw)) {
                if (err && errn) {
                    snprintf(err, errn, "unknown Widevine v8 function table");
                }
                slimvine_log("[cdm] %s: unexpected v8 function table", slot->path);
                slot->mark_failed();
                return nullptr;
            }
            cdm::Host11 *host =
                static_cast<cdm::Host11 *>(runtime.host_interface(cdm::Host11::kVersion));
            return new WidevineV8Adapter(static_cast<cdm::Module8 *>(raw), host);
        }
        return static_cast<cdm::Module11 *>(raw);
    }
};

const ModuleBackend &widevine_backend_ref() { return widevine_backend(); }

} // namespace

const ModuleBackend &widevine_backend() {
    static WidevineBackend backend;
    return backend;
}

#ifdef SLIMVINE_TEST_HOOKS
void widevine_test_reset() {
    for (LibrarySlot *slot : g_widevine_slots) {
        slot->fit.store(0);
        slot->tried = slot->handle != nullptr;
    }
}
#endif

const ProviderDescriptor &slimvine_provider_descriptor() {
    static const ProviderDescriptor descriptor = {
        "slimvine-wv",
        "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed",
        "com.widevine.alpha",
        "Google",
        "14.0.0",
        "slimvine webOS Widevine (TV CDM)",
        "AESCTR",
        "edef8ba979d64acea3c827dcd51d21ed",
        10,
        widevine_backend_ref,
    };
    return descriptor;
}

} // namespace slimvine
