// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-native test stub for the webOS CDM ABI. It is never shipped or linked
// into the real plugins. Scenarios are selected with SLIMVINE_STUB_SCENARIO
// (comma-separated tokens) so tests exercise the real loader/adapter/runtime
// boundaries without any LG or DRM binaries.
#include "cdm_abi.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>
#include <string>
#include <vector>

using namespace slimvine;

namespace {

struct Scenario {
    bool create_fail = false;
    bool init_false = false;
    bool reject_create = false;
    bool empty_session = false;
    bool empty_promise_with_message = false;
    bool reject_v11 = false;
    bool update_fail = false;
    bool renewal_on_update = false;
    int renewal_message_type = 1;
    bool emit_keys = true;
    bool no_request_message = false;
    bool decrypt_error = false;
    bool decrypt_no_key = false;
    bool decrypt_null_buffer = false;
    bool decrypt_report_video = false;
    bool remove_fail = false;
    bool close_fail = false;
    bool load_fail = false;
};

Scenario read_scenario() {
    Scenario sc;
    const char *raw = getenv("SLIMVINE_STUB_SCENARIO");
    if (!raw) {
        return sc;
    }
    std::string text(raw);
    size_t start = 0;
    while (start <= text.size()) {
        size_t comma = text.find(',', start);
        std::string token = text.substr(start, comma == std::string::npos ? std::string::npos
                                                                          : comma - start);
        if (token == "create_fail") sc.create_fail = true;
        else if (token == "init_false") sc.init_false = true;
        else if (token == "reject_create") sc.reject_create = true;
        else if (token == "empty_session") sc.empty_session = true;
        else if (token == "empty_promise_with_message") sc.empty_promise_with_message = true;
        else if (token == "reject_v11") sc.reject_v11 = true;
        else if (token == "update_fail") sc.update_fail = true;
        else if (token == "renewal") sc.renewal_on_update = true;
        else if (token == "renewal_type0") {
            sc.renewal_on_update = true;
            sc.renewal_message_type = 0;
        } else if (token == "no_keys") sc.emit_keys = false;
        else if (token == "no_request_message") sc.no_request_message = true;
        else if (token == "decrypt_error") sc.decrypt_error = true;
        else if (token == "decrypt_no_key") sc.decrypt_no_key = true;
        else if (token == "decrypt_null_buffer") sc.decrypt_null_buffer = true;
        else if (token == "decrypt_report_video") sc.decrypt_report_video = true;
        else if (token == "remove_fail") sc.remove_fail = true;
        else if (token == "close_fail") sc.close_fail = true;
        else if (token == "load_fail") sc.load_fail = true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return sc;
}

std::string env_string(const char *name, const char *fallback) {
    const char *v = getenv(name);
    return v && *v ? v : fallback;
}

struct StubCore {
    int version;
    void *host;
    Scenario sc;
    std::string session_id;
    std::string request;
    std::string renewal;
    std::vector<uint8_t> key_id;

    StubCore(int v, void *h_host, Scenario scenario)
        : version(v),
          host(h_host),
          sc(scenario),
          session_id("stub-session"),
          request(env_string("SLIMVINE_STUB_REQUEST", "stub-request")),
          renewal(env_string("SLIMVINE_STUB_RENEWAL", "stub-renewal")),
          key_id{0x11, 0x22, 0x33, 0x44} {}

    cdm::Buffer *allocate(uint32_t n) {
        switch (version) {
        case 7:
            return static_cast<cdm::Host7 *>(host)->Allocate(n);
        case 8:
            return static_cast<cdm::Host8 *>(host)->Allocate(n);
        case 10:
            return static_cast<cdm::Host10 *>(host)->Allocate(n);
        default:
            return static_cast<cdm::Host11 *>(host)->Allocate(n);
        }
    }

    void resolve(uint32_t promise) {
        switch (version) {
        case 7: static_cast<cdm::Host7 *>(host)->OnResolvePromise(promise); break;
        case 8: static_cast<cdm::Host8 *>(host)->OnResolvePromise(promise); break;
        case 10: static_cast<cdm::Host10 *>(host)->OnResolvePromise(promise); break;
        default: static_cast<cdm::Host11 *>(host)->OnResolvePromise(promise); break;
        }
    }

    void resolve_new(uint32_t promise, const char *sid) {
        uint32_t n = sid ? static_cast<uint32_t>(strlen(sid)) : 0;
        switch (version) {
        case 7: static_cast<cdm::Host7 *>(host)->OnResolveNewSessionPromise(promise, sid, n); break;
        case 8: static_cast<cdm::Host8 *>(host)->OnResolveNewSessionPromise(promise, sid, n); break;
        case 10: static_cast<cdm::Host10 *>(host)->OnResolveNewSessionPromise(promise, sid, n); break;
        default: static_cast<cdm::Host11 *>(host)->OnResolveNewSessionPromise(promise, sid, n); break;
        }
    }

    void reject(uint32_t promise) {
        static const char msg[] = "stub rejected";
        switch (version) {
        case 7:
            static_cast<cdm::Host7 *>(host)->OnRejectPromise(
                promise, cdm::kInvalidStateError7, 77, msg, sizeof(msg) - 1);
            break;
        case 8:
            static_cast<cdm::Host8 *>(host)->OnRejectPromise(
                promise, cdm::kInvalidStateError8, 77, msg, sizeof(msg) - 1);
            break;
        case 10:
            static_cast<cdm::Host10 *>(host)->OnRejectPromise(
                promise, cdm::Exception::kInvalidStateError, 77, msg, sizeof(msg) - 1);
            break;
        default:
            static_cast<cdm::Host11 *>(host)->OnRejectPromise(
                promise, cdm::Exception::kInvalidStateError, 77, msg, sizeof(msg) - 1);
            break;
        }
    }

    void message(const char *sid, int type, const std::string &data) {
        uint32_t n = static_cast<uint32_t>(strlen(sid));
        const char *msg = data.data();
        uint32_t mn = static_cast<uint32_t>(data.size());
        switch (version) {
        case 7:
            static_cast<cdm::Host7 *>(host)->OnSessionMessage(
                sid, n, static_cast<cdm::MessageType>(type), msg, mn, nullptr, 0);
            break;
        case 8:
            static_cast<cdm::Host8 *>(host)->OnSessionMessage(
                sid, n, static_cast<cdm::MessageType>(type), msg, mn, nullptr, 0);
            break;
        case 10:
            static_cast<cdm::Host10 *>(host)->OnSessionMessage(
                sid, n, static_cast<cdm::MessageType>(type), msg, mn);
            break;
        default:
            static_cast<cdm::Host11 *>(host)->OnSessionMessage(
                sid, n, static_cast<cdm::MessageType>(type), msg, mn);
            break;
        }
    }

    void notify_initialized(bool ok) {
        switch (version) {
        case 7: break; /* v7 has no Initialize callback */
        case 8: break; /* v8 has no OnInitialized callback */
        case 10: static_cast<cdm::Host10 *>(host)->OnInitialized(ok); break;
        default: static_cast<cdm::Host11 *>(host)->OnInitialized(ok); break;
        }
    }

    void send_server_certificate(uint32_t promise) {
        resolve(promise);
    }

    void create_session(uint32_t promise, cdm::SessionType, const uint8_t *, uint32_t,
                        bool empty_type_string = false, const char * = nullptr, uint32_t = 0) {
        (void) empty_type_string;
        if (sc.reject_create) {
            reject(promise);
            return;
        }
        if (sc.empty_session) {
            resolve_new(promise, nullptr);
            return;
        }
        if (sc.empty_promise_with_message) {
            message(session_id.c_str(), 0, request);
            resolve(promise);
            return;
        }
        resolve_new(promise, session_id.c_str());
        if (!sc.no_request_message) {
            message(session_id.c_str(), 0, request);
        }
    }

    void load_session(uint32_t promise, const char *sid) {
        if (sc.load_fail) {
            reject(promise);
        } else {
            resolve_new(promise, sid);
        }
    }

    void update_session(uint32_t promise, const char *sid, const char *data, uint32_t data_size,
                        uint8_t) {
        (void) data;
        (void) data_size;
        if (sc.update_fail) {
            reject(promise);
            return;
        }
        resolve(promise);
        if (sc.emit_keys) {
            cdm::KeyInformation ki = {};
            ki.key_id = key_id.data();
            ki.key_id_size = static_cast<uint32_t>(key_id.size());
            ki.status = cdm::kUsable;
            ki.system_code = 0;
            uint32_t n = static_cast<uint32_t>(strlen(sid));
            switch (version) {
            case 7:
                static_cast<cdm::Host7 *>(host)->OnSessionKeysChange(sid, n, true, &ki, 1);
                break;
            case 8:
                static_cast<cdm::Host8 *>(host)->OnSessionKeysChange(sid, n, true, &ki, 1);
                break;
            case 10:
                static_cast<cdm::Host10 *>(host)->OnSessionKeysChange(sid, n, true, &ki, 1);
                break;
            default:
                static_cast<cdm::Host11 *>(host)->OnSessionKeysChange(sid, n, true, &ki, 1);
                break;
            }
        }
        if (sc.renewal_on_update) {
            message(sid, sc.renewal_message_type, renewal);
        }
    }

    void close_session(uint32_t promise, const char *sid) {
        if (sc.close_fail) {
            reject(promise);
            return;
        }
        resolve(promise);
        uint32_t n = static_cast<uint32_t>(strlen(sid));
        switch (version) {
        case 7: static_cast<cdm::Host7 *>(host)->OnSessionClosed(sid, n); break;
        case 8: static_cast<cdm::Host8 *>(host)->OnSessionClosed(sid, n); break;
        case 10: static_cast<cdm::Host10 *>(host)->OnSessionClosed(sid, n); break;
        default: static_cast<cdm::Host11 *>(host)->OnSessionClosed(sid, n); break;
        }
    }

    void remove_session(uint32_t promise) {
        if (sc.remove_fail) reject(promise);
        else resolve(promise);
    }

    cdm::Status decrypt_common(const uint8_t *data, uint32_t data_size, bool video,
                               int64_t timestamp, cdm::DecryptedBlock *out) {
        if (sc.decrypt_error) return cdm::kDecryptError;
        if (sc.decrypt_no_key) return cdm::kNoKey;
        if (sc.decrypt_null_buffer) return cdm::kSuccess;
        std::vector<uint8_t> result;
        if (sc.decrypt_report_video) {
            result.push_back(video ? 1 : 0);
        } else if (data && data_size) {
            result.assign(data, data + data_size);
        } else {
            result.push_back(0x42);
        }
        cdm::Buffer *buffer = allocate(static_cast<uint32_t>(result.size()));
        if (!buffer) return cdm::kDecryptError;
        memcpy(buffer->Data(), result.data(), result.size());
        buffer->SetSize(static_cast<uint32_t>(result.size()));
        if (out) {
            out->SetDecryptedBuffer(buffer);
            out->SetTimestamp(timestamp);
        } else {
            buffer->Destroy();
            return cdm::kDecryptError;
        }
        return cdm::kSuccess;
    }

    cdm::Status decrypt_legacy(const cdm::InputBufferLegacy &in, cdm::DecryptedBlock *out) {
        return decrypt_common(in.data, in.data_size, in.is_video != 0, in.timestamp, out);
    }

    cdm::Status decrypt_v2(const cdm::InputBufferV2 &in, cdm::DecryptedBlock *out,
                           cdm::StreamType stream) {
        return decrypt_common(in.data, in.data_size, stream == cdm::kStreamTypeVideo, in.timestamp,
                              out);
    }

    void query_output_protection(cdm::QueryResult result, uint32_t links, uint32_t protection) {
        (void) result;
        (void) links;
        (void) protection;
    }

    void platform_challenge(const cdm::PlatformChallengeResponse &response) {
        (void) response;
    }

    void storage_id(uint32_t version_arg, const uint8_t *id, uint32_t size) {
        (void) version_arg;
        (void) id;
        (void) size;
    }

    void timer(void *context) { (void) context; }
};

class StubModule7 final : public cdm::Module7 {
public:
    StubModule7(void *host, Scenario sc) : core_(7, host, sc) {}

    void SetServerCertificate(uint32_t p, const uint8_t *, uint32_t) override {
        core_.send_server_certificate(p);
    }
    void CreateSessionAndGenerateRequest(uint32_t p, cdm::SessionType st, const char *type,
                                         uint32_t type_size, const uint8_t *data,
                                         uint32_t data_size) override {
        (void) type;
        (void) type_size;
        core_.create_session(p, st, data, data_size);
    }
    void LoadSession(uint32_t p, cdm::SessionType, const char *sid, uint32_t) override {
        core_.load_session(p, sid);
    }
    void UpdateSession(uint32_t p, const char *sid, uint32_t, const uint8_t *r, uint32_t rn) override {
        core_.update_session(p, sid, reinterpret_cast<const char *>(r), rn, 0);
    }
    void CloseSession(uint32_t p, const char *sid, uint32_t) override {
        core_.close_session(p, sid);
    }
    void RemoveSession(uint32_t p, const char *, uint32_t) override {
        core_.remove_session(p);
    }
    void TimerExpired(void *context) override { core_.timer(context); }
    cdm::Status Decrypt(const cdm::InputBufferLegacy &in, cdm::DecryptedBlock *out) override {
        return core_.decrypt_legacy(in, out);
    }
    cdm::Status InitializeAudioDecoder(const cdm::AudioDecoderConfigLegacy &) override {
        return cdm::kDecodeError;
    }
    cdm::Status InitializeVideoDecoder(const cdm::VideoDecoderConfigLegacy &) override {
        return cdm::kDecodeError;
    }
    void DeinitializeDecoder(cdm::StreamType) override {}
    void ResetDecoder(cdm::StreamType) override {}
    cdm::Status DecryptAndDecodeFrame(const cdm::InputBufferLegacy &, cdm::VideoFrame *) override {
        return cdm::kDecodeError;
    }
    cdm::Status DecryptAndDecodeSamples(const cdm::InputBufferLegacy &, cdm::AudioFrames *) override {
        return cdm::kDecodeError;
    }
    void OnPlatformChallengeResponse(const cdm::PlatformChallengeResponse &r) override {
        core_.platform_challenge(r);
    }
    void OnQueryOutputProtectionStatus(cdm::QueryResult r, uint32_t l, uint32_t p) override {
        core_.query_output_protection(r, l, p);
    }
    void Destroy() override { delete this; }

private:
    ~StubModule7() override {}
    StubCore core_;
};

class StubModule11 final : public cdm::Module11 {
public:
    StubModule11(void *host, int version, Scenario sc) : core_(version, host, sc) {}

    void Initialize(bool, bool, bool) override { core_.notify_initialized(!core_.sc.init_false); }
    void GetStatusForPolicy(uint32_t p, const cdm::Policy &) override { core_.reject(p); }
    void SetServerCertificate(uint32_t p, const uint8_t *, uint32_t) override {
        core_.send_server_certificate(p);
    }
    void CreateSessionAndGenerateRequest(uint32_t p, cdm::SessionType st, cdm::InitDataType,
                                         const uint8_t *data, uint32_t data_size) override {
        core_.create_session(p, st, data, data_size);
    }
    void LoadSession(uint32_t p, cdm::SessionType, const char *sid, uint32_t) override {
        core_.load_session(p, sid);
    }
    void UpdateSession(uint32_t p, const char *sid, uint32_t, const uint8_t *r, uint32_t rn) override {
        core_.update_session(p, sid, reinterpret_cast<const char *>(r), rn, 0);
    }
    void CloseSession(uint32_t p, const char *sid, uint32_t) override {
        core_.close_session(p, sid);
    }
    void RemoveSession(uint32_t p, const char *, uint32_t) override {
        core_.remove_session(p);
    }
    void TimerExpired(void *context) override { core_.timer(context); }
    cdm::Status Decrypt(const cdm::InputBufferV2 &in, cdm::DecryptedBlock *out,
                        cdm::StreamType stream) override {
        return core_.decrypt_v2(in, out, stream);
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
    void OnPlatformChallengeResponse(const cdm::PlatformChallengeResponse &r) override {
        core_.platform_challenge(r);
    }
    void OnQueryOutputProtectionStatus(cdm::QueryResult r, uint32_t l, uint32_t p) override {
        core_.query_output_protection(r, l, p);
    }
    void OnStorageId(uint32_t v, const uint8_t *id, uint32_t n) override {
        core_.storage_id(v, id, n);
    }
    void Destroy() override { delete this; }

private:
    ~StubModule11() override {}
    StubCore core_;
};

/* v8 uses a hand-built vtable so its legacy symbol table can match the exact
 * symbols the real webOS 4 library exports. */
struct StubModule8 {
    void **vtable;
    StubCore core;
    StubModule8(void *host, Scenario sc) : vtable(nullptr), core(8, host, sc) {}
};

StubModule8 *as8(void *self) { return static_cast<StubModule8 *>(self); }

void v8_initialize(void *, bool, bool) {}
void v8_set_cert(void *self, uint32_t p, const uint8_t *, uint32_t) {
    as8(self)->core.send_server_certificate(p);
}
void v8_create(void *self, uint32_t p, cdm::SessionType st, cdm::InitDataType,
               const uint8_t *data, uint32_t n) {
    as8(self)->core.create_session(p, st, data, n);
}
void v8_load(void *self, uint32_t p, cdm::SessionType, const char *sid, uint32_t) {
    as8(self)->core.load_session(p, sid);
}
void v8_update(void *self, uint32_t p, const char *sid, uint32_t, const uint8_t *data,
               uint32_t n) {
    as8(self)->core.update_session(p, sid, reinterpret_cast<const char *>(data), n, 0);
}
void v8_close(void *self, uint32_t p, const char *sid, uint32_t) {
    as8(self)->core.close_session(p, sid);
}
void v8_remove(void *self, uint32_t p, const char *, uint32_t) {
    as8(self)->core.remove_session(p);
}
void v8_timer(void *self, void *context) { as8(self)->core.timer(context); }

#ifndef STUB_BAD_V8_TABLE
#define V8_EXPORT(name) __asm__(name) __attribute__((visibility("default")))
#else
#define V8_EXPORT(name) __attribute__((visibility("default")))
#endif

extern "C" cdm::Status v8_decrypt(void *self, const cdm::InputBufferLegacy *in,
                                  cdm::DecryptedBlock *out)
    V8_EXPORT("_ZN5wvcdm27WvContentDecryptionModule_87DecryptERKN3cdm11InputBufferEPNS1_14DecryptedBlockE");
extern "C" cdm::Status v8_decrypt(void *self, const cdm::InputBufferLegacy *in,
                                  cdm::DecryptedBlock *out) {
    return as8(self)->core.decrypt_legacy(*in, out);
}

void v8_webos_reserved1(void *) {}
cdm::Status v8_init_audio(void *self, const cdm::AudioDecoderConfigLegacy *) {
    (void) self;
    return cdm::kDecodeError;
}
cdm::Status v8_init_video(void *self, const cdm::VideoDecoderConfigLegacy *) {
    (void) self;
    return cdm::kDecodeError;
}
void v8_deinit(void *, cdm::StreamType) {}
void v8_reset(void *, cdm::StreamType) {}
cdm::Status v8_decrypt_frame(void *self, const cdm::InputBufferLegacy *, cdm::VideoFrame *) {
    (void) self;
    return cdm::kDecodeError;
}
cdm::Status v8_decrypt_samples(void *self, const cdm::InputBufferLegacy *, cdm::AudioFrames *) {
    (void) self;
    return cdm::kDecodeError;
}
void v8_platform(void *self, const cdm::PlatformChallengeResponse *r) {
    as8(self)->core.platform_challenge(*r);
}

extern "C" void v8_query(void *self, cdm::QueryResult result, uint32_t links, uint32_t protection)
    V8_EXPORT("_ZN5wvcdm27WvContentDecryptionModule_829OnQueryOutputProtectionStatusEN3cdm11QueryResultEjj");
extern "C" void v8_query(void *self, cdm::QueryResult result, uint32_t links,
                          uint32_t protection) {
    as8(self)->core.query_output_protection(result, links, protection);
}

void v8_webos_reserved2(void *) {}

extern "C" void v8_destroy(void *self)
    V8_EXPORT("_ZN5wvcdm27WvContentDecryptionModule_87DestroyEv");
extern "C" void v8_destroy(void *self) { delete as8(self); }

void *v8_vtable[] = {
    reinterpret_cast<void *>(&v8_initialize),
    reinterpret_cast<void *>(&v8_set_cert),
    reinterpret_cast<void *>(&v8_create),
    reinterpret_cast<void *>(&v8_load),
    reinterpret_cast<void *>(&v8_update),
    reinterpret_cast<void *>(&v8_close),
    reinterpret_cast<void *>(&v8_remove),
    reinterpret_cast<void *>(&v8_timer),
    reinterpret_cast<void *>(&v8_decrypt),
    reinterpret_cast<void *>(&v8_webos_reserved1),
    reinterpret_cast<void *>(&v8_init_audio),
    reinterpret_cast<void *>(&v8_init_video),
    reinterpret_cast<void *>(&v8_deinit),
    reinterpret_cast<void *>(&v8_reset),
    reinterpret_cast<void *>(&v8_decrypt_frame),
    reinterpret_cast<void *>(&v8_decrypt_samples),
    reinterpret_cast<void *>(&v8_platform),
    reinterpret_cast<void *>(&v8_query),
    reinterpret_cast<void *>(&v8_webos_reserved2),
    reinterpret_cast<void *>(&v8_destroy),
    reinterpret_cast<void *>(&v8_webos_reserved2),
    reinterpret_cast<void *>(&v8_webos_reserved2),
};

} // namespace

extern "C" __attribute__((visibility("default"))) void InitializeCdmModule() {}
extern "C" __attribute__((visibility("default"))) void InitializeCdmModule_10() {}

extern "C" __attribute__((visibility("default"))) const char *GetCdmVersion() {
    return "stub-1.0";
}

extern "C" __attribute__((visibility("default"))) void *CreateCdmInstance(
    int interface_version, const char *key_system, uint32_t key_system_size,
    SlimvineCdmHostFn get_host, void *user_data) {
    Scenario sc = read_scenario();
    if (sc.create_fail) return nullptr;
    if (interface_version == 11 && sc.reject_v11) return nullptr;
    if (!get_host) return nullptr;
    if (key_system_size == 0) {
        /* allow tests to provide a key system or not */
    }
    void *host = get_host(interface_version == 7   ? 7
                          : interface_version == 8 ? 8
                          : interface_version == 10 ? 10
                                                    : 11,
                          user_data);
    if (!host) return nullptr;
    if (interface_version == 7) {
        return new StubModule7(host, sc);
    }
    if (interface_version == 8) {
        StubModule8 *m = new StubModule8(host, sc);
        m->vtable = v8_vtable;
        return m;
    }
    if (interface_version == 10 || interface_version == 11) {
        return new StubModule11(host, interface_version, sc);
    }
    (void) key_system;
    return nullptr;
}
