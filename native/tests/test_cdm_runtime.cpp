// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <stdint.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "cdm_runtime.h"
#include "support/fake_module.h"
#include "support/test_env.h"

using namespace slimvine;
using namespace slimvine_test;
using namespace std::chrono_literals;

namespace {

struct EventCapture {
    struct Message {
        std::string sid;
        int type;
        std::vector<uint8_t> data;
    };
    struct Key {
        std::vector<uint8_t> id;
        int state;
    };
    std::mutex mu;
    std::vector<Message> messages;
    std::vector<std::pair<std::string, std::vector<Key>>> keys;
    std::vector<std::string> closed;

    static void on_message(void *user, const char *sid, int type, const uint8_t *msg,
                           uint32_t len) {
        auto *self = static_cast<EventCapture *>(user);
        std::lock_guard<std::mutex> lock(self->mu);
        Message m;
        m.sid = sid ? sid : "";
        m.type = type;
        if (msg && len) m.data.assign(msg, msg + len);
        self->messages.push_back(m);
    }
    static void on_keys(void *user, const char *sid, const KeyRecord *keys, int count) {
        auto *self = static_cast<EventCapture *>(user);
        std::lock_guard<std::mutex> lock(self->mu);
        std::vector<Key> list;
        for (int i = 0; i < count; i++) {
            Key k;
            if (keys[i].id && keys[i].len) k.id.assign(keys[i].id, keys[i].id + keys[i].len);
            k.state = keys[i].state;
            list.push_back(k);
        }
        self->keys.emplace_back(sid ? sid : "", list);
    }
    static void on_closed(void *user, const char *sid) {
        auto *self = static_cast<EventCapture *>(user);
        std::lock_guard<std::mutex> lock(self->mu);
        self->closed.emplace_back(sid ? sid : "");
    }
};

template <typename Pred>
bool wait_for(Pred pred, int timeout_ms = 2000) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

struct Harness {
    FakeConfig cfg;
    FakeStats stats;
    FakeBackend backend{cfg, stats};
    EventCapture capture;
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar no_cdm_dir{"SLIMVINE_CDM_DIR", nullptr};

    EventSink events() {
        EventSink sink;
        sink.user = &capture;
        sink.message = EventCapture::on_message;
        sink.keys = EventCapture::on_keys;
        sink.closed = EventCapture::on_closed;
        return sink;
    }

    Runtime *open(char *err = nullptr, size_t errn = 0) {
        char local[256] = "";
        EventSink sink = events();
        Runtime *rt = Runtime::open(backend, sink, err ? err : local,
                                    err ? errn : sizeof(local));
        return rt;
    }
};

struct RuntimeDeleter {
    void operator()(Runtime *runtime) const {
        if (runtime) runtime->close();
    }
};
using RuntimePtr = std::unique_ptr<Runtime, RuntimeDeleter>;

RuntimePtr open_or_fail(Harness &h) {
    char err[256] = "";
    Runtime *rt = h.open(err, sizeof(err));
    INFO("open error: " << err);
    REQUIRE(rt != nullptr);
    return RuntimePtr(rt);
}

class RecordingFileClient final : public cdm::FileIOClient {
public:
    bool wait_open(int expected = 1) {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait_for(lock, 2s, [&] { return open_calls >= expected; });
        return open_calls >= expected;
    }
    bool wait_read(int expected = 1) {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait_for(lock, 2s, [&] { return read_calls >= expected; });
        return read_calls >= expected;
    }
    bool wait_write(int expected = 1) {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait_for(lock, 2s, [&] { return write_calls >= expected; });
        return write_calls >= expected;
    }

    void OnOpenComplete(Status status) override {
        std::lock_guard<std::mutex> lock(mu);
        open_calls++;
        last_open = status;
        cv.notify_all();
    }
    void OnReadComplete(Status status, const uint8_t *data, uint32_t size) override {
        std::lock_guard<std::mutex> lock(mu);
        read_calls++;
        last_read = status;
        if (data && size) read_data.assign(data, data + size);
        else read_data.clear();
        cv.notify_all();
    }
    void OnWriteComplete(Status status) override {
        std::lock_guard<std::mutex> lock(mu);
        write_calls++;
        last_write = status;
        cv.notify_all();
    }

    std::mutex mu;
    std::condition_variable cv;
    int open_calls = 0;
    int read_calls = 0;
    int write_calls = 0;
    Status last_open = Status::kError;
    Status last_read = Status::kError;
    Status last_write = Status::kError;
    std::vector<uint8_t> read_data;
};

} // namespace

TEST_CASE("Runtime open failure and success paths", "[cdm_runtime]") {
    SECTION("backend unavailable") {
        Harness h;
        h.cfg.available = false;
        char err[256] = "";
        Runtime *rt = h.open(err, sizeof(err));
        REQUIRE(rt == nullptr);
        REQUIRE(std::string(err).find("not available") != std::string::npos);
        REQUIRE(h.stats.create_instance_calls == 0);
    }

    SECTION("backend create failure forwards its error") {
        Harness h;
        h.cfg.create_returns_null = true;
        h.cfg.create_error = "cannot create instance";
        char err[256] = "";
        Runtime *rt = h.open(err, sizeof(err));
        REQUIRE(rt == nullptr);
        REQUIRE(std::string(err) == "cannot create instance");
        REQUIRE(h.stats.create_instance_calls == 1);
        REQUIRE(h.stats.mark_failed_calls == 0);
    }

    SECTION("removed initialization marks backend failed") {
        Harness h;
        h.cfg.init_success = false;
        char err[256] = "";
        Runtime *rt = h.open(err, sizeof(err));
        REQUIRE(rt == nullptr);
        REQUIRE(std::string(err) == "Initialize failed");
        REQUIRE(h.stats.initialize_calls == 1);
        REQUIRE(h.stats.last_hw);
        REQUIRE(h.stats.mark_failed_calls == 1);
        REQUIRE(h.stats.mark_ready_calls == 0);
        REQUIRE(h.stats.destroy_calls == 1);
    }

    SECTION("successful open sets backend flags and metadata") {
        Harness h;
        h.cfg.allow_di = false;
        h.cfg.allow_ps = false;
        h.cfg.secure_video = true;
        h.cfg.svp_version = 33;
        RuntimePtr rt = open_or_fail(h);
        REQUIRE(rt->key_system() == std::string("test.system"));
        REQUIRE(rt->drm_type() == std::string("TEST_DRM"));
        REQUIRE(rt->svp_version() == 33);
        REQUIRE(rt->secure_video());
        REQUIRE(h.stats.prepare_environment_calls == 1);
        REQUIRE(h.stats.storage_root == h.temp.path());
        REQUIRE(h.stats.mark_ready_calls == 1);
        REQUIRE(h.stats.initialize_calls == 1);
        REQUIRE_FALSE(h.stats.last_di);
        REQUIRE_FALSE(h.stats.last_ps);
        REQUIRE(h.stats.last_hw);
        rt.reset();
        REQUIRE(h.stats.destroy_calls == 1);
    }
}

TEST_CASE("default_storage_root follows environment precedence", "[cdm_runtime]") {
    {
        EnvVar a("ATL_DRM_STORAGE_DIR", "/tmp/a");
        EnvVar c("SLIMVINE_CDM_DIR", "/tmp/b");
        REQUIRE(std::string(default_storage_root()) == "/tmp/a");
    }
    {
        EnvVar a("ATL_DRM_STORAGE_DIR", nullptr);
        EnvVar c("SLIMVINE_CDM_DIR", "/tmp/b");
        REQUIRE(std::string(default_storage_root()) == "/tmp/b");
    }
    {
        EnvVar a("ATL_DRM_STORAGE_DIR", nullptr);
        EnvVar c("SLIMVINE_CDM_DIR", nullptr);
        REQUIRE(std::string(default_storage_root()) == "/tmp/slimvine-cdm");
    }
}

TEST_CASE("Runtime session promises, types and events", "[cdm_runtime]") {
    Harness h;
    h.cfg.session_id = "stub-session";
    h.cfg.key_request = "stub-request";
    RuntimePtr rt = open_or_fail(h);

    char err[256] = "";
    char sid[256] = "";
    REQUIRE(rt->create_session(0, "bogus", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("not supported") != std::string::npos);

    const uint8_t init_data[] = {1, 2, 3};
    REQUIRE(rt->create_session(0, "cenc", init_data, sizeof(init_data), sid, sizeof(sid), err,
                               sizeof(err)) == 0);
    REQUIRE(std::string(sid) == "stub-session");
    REQUIRE(h.stats.create_session_calls == 1);
    REQUIRE(h.stats.last_session_type == cdm::kTemporary);
    REQUIRE(h.stats.last_init_type == cdm::kCenc);
    REQUIRE(h.stats.last_init_data == std::vector<uint8_t>({1, 2, 3}));
    REQUIRE(h.capture.messages.size() == 1);
    REQUIRE(h.capture.messages[0].sid == "stub-session");
    REQUIRE(h.capture.messages[0].type == 0);
    REQUIRE(std::string(h.capture.messages[0].data.begin(), h.capture.messages[0].data.end()) ==
            "stub-request");

    h.cfg.session_id = "persistent-1";
    REQUIRE(rt->create_session(1, "keyids", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(h.stats.last_session_type == cdm::kPersistentLicense);
    REQUIRE(h.stats.last_init_type == cdm::kKeyIds);
    REQUIRE(h.stats.last_init_data.empty());

    h.cfg.session_id = "webm-1";
    REQUIRE(rt->create_session(0, "webm", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(h.stats.last_init_type == cdm::kWebM);

    /* LoadSession success and failure. */
    REQUIRE(rt->load_session("persistent-1", err, sizeof(err)) == 0);
    REQUIRE(h.stats.load_session_calls == 1);
    REQUIRE(h.stats.last_load_sid == "persistent-1");
    h.cfg.load_ok = false;
    REQUIRE(rt->load_session("missing", err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("fake-rejected (exception 2, code 42)") !=
            std::string::npos);
    h.cfg.load_ok = true;

    /* UpdateSession success, event keys and failure. */
    const uint8_t license[] = {9, 8};
    REQUIRE(rt->update_session("stub-session", license, sizeof(license), err, sizeof(err)) == 0);
    REQUIRE(h.stats.update_session_calls == 1);
    REQUIRE(h.stats.last_update_sid == "stub-session");
    REQUIRE(h.stats.last_update_data == std::vector<uint8_t>({9, 8}));
    REQUIRE(h.capture.keys.size() == 1);
    REQUIRE(h.capture.keys[0].second.size() == 1);
    REQUIRE(h.capture.keys[0].second[0].state == kKeyUsable);

    h.cfg.update_ok = false;
    REQUIRE(rt->update_session("stub-session", license, sizeof(license), err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("fake-rejected") != std::string::npos);
    h.cfg.update_ok = true;

    /* Certificate promise via key-status resolution. */
    h.cfg.resolve_via_key_status = true;
    REQUIRE(rt->set_certificate(license, sizeof(license), err, sizeof(err)) == 0);
    REQUIRE(h.stats.set_server_certificate_calls == 1);
    h.cfg.resolve_via_key_status = false;

    /* Reject overloads for v7/v8/v10-v11 error types. */
    h.cfg.create_ok = false;
    h.cfg.reject_kind = 7;
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("error 11, code 42") != std::string::npos);
    h.cfg.reject_kind = 8;
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("error 11, code 42") != std::string::npos);
    h.cfg.reject_kind = 11;
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
    REQUIRE(std::string(err).find("exception 2, code 42") != std::string::npos);
    h.cfg.create_ok = true;

    /* RemoveSession, CloseSession and closed event. */
    REQUIRE(rt->remove_session("stub-session", err, sizeof(err)) == 0);
    REQUIRE(h.stats.remove_session_calls == 1);
    h.cfg.remove_ok = false;
    REQUIRE(rt->remove_session("stub-session", err, sizeof(err)) != 0);
    h.cfg.remove_ok = true;

    REQUIRE(rt->close_session("stub-session", err, sizeof(err)) == 0);
    REQUIRE(h.stats.close_session_calls == 1);
    REQUIRE(h.stats.last_close_sid == "stub-session");
    REQUIRE(!h.capture.closed.empty());
    REQUIRE(h.capture.closed.back() == "stub-session");

    h.cfg.close_ok = false;
    REQUIRE(rt->close_session("missing", err, sizeof(err)) != 0);
    h.cfg.close_ok = true;
}

TEST_CASE("Runtime handles session id fallback and empty resolution", "[cdm_runtime]") {
    SECTION("message announces id before empty promise resolution") {
        Harness h;
        h.cfg.session_id = "message-sid";
        h.cfg.create_empty_promise = true;
        h.cfg.create_message_before_resolve = true;
        h.cfg.key_request = "req-bytes";
        RuntimePtr rt = open_or_fail(h);
        char sid[256] = "";
        char err[256] = "";
        REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
        REQUIRE(std::string(sid) == "message-sid");
        REQUIRE(h.capture.messages.size() == 1);
    }

    SECTION("empty promise without announced id fails") {
        Harness h;
        h.cfg.create_empty_promise = true;
        h.cfg.create_message_before_resolve = false;
        RuntimePtr rt = open_or_fail(h);
        char sid[256] = "";
        char err[256] = "";
        REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
        REQUIRE(std::string(err) == "CDM returned no session ID");
    }

    SECTION("empty session id from callback fails") {
        Harness h;
        h.cfg.create_empty_session = true;
        RuntimePtr rt = open_or_fail(h);
        char sid[256] = "";
        char err[256] = "";
        REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) != 0);
        REQUIRE(std::string(err) == "SessionNotFound");
    }
}

TEST_CASE("Runtime host callbacks and key state mapping", "[cdm_runtime]") {
    Harness h;
    RuntimePtr rt = open_or_fail(h);
    auto *h7 = static_cast<cdm::Host7 *>(rt->host_interface(7));
    auto *h8 = static_cast<cdm::Host8 *>(rt->host_interface(8));
    auto *h10 = static_cast<cdm::Host10 *>(rt->host_interface(10));
    auto *h11 = static_cast<cdm::Host11 *>(rt->host_interface(11));
    REQUIRE(h7 != nullptr);
    REQUIRE(h8 != nullptr);
    REQUIRE(h10 != nullptr);
    REQUIRE(h11 != nullptr);

    /* Allocate / Buffer contract. */
    cdm::Buffer *buffer = h11->Allocate(4);
    REQUIRE(buffer != nullptr);
    REQUIRE(buffer->Capacity() == 4);
    REQUIRE(buffer->Data() != nullptr);
    REQUIRE(buffer->Size() == 0);
    buffer->SetSize(2);
    REQUIRE(buffer->Size() == 2);
    buffer->SetSize(99);
    REQUIRE(buffer->Size() == 4);
    buffer->Destroy();
    cdm::Buffer *empty = h11->Allocate(0);
    REQUIRE(empty != nullptr);
    REQUIRE(empty->Capacity() == 0);
    empty->Destroy();

    REQUIRE(h11->GetCurrentWallTime() > 1.0e9);

    /* Timer, challenge, output protection, storage ID. */
    int timer_context = 0;
    h11->SetTimer(0, &timer_context);
    REQUIRE(wait_for([&] { return h.stats.timer_calls >= 1; }));
    REQUIRE(h.stats.last_timer_context == &timer_context);

    h7->SendPlatformChallenge("svc", 3, "ch", 2);
    REQUIRE(wait_for([&] { return h.stats.platform_challenge_calls >= 1; }));

    h11->QueryOutputProtectionStatus();
    REQUIRE(wait_for([&] { return h.stats.query_output_calls >= 1; }));
    REQUIRE(h.stats.last_query_result == cdm::kQuerySucceeded);
    REQUIRE(h.stats.last_query_links == cdm::kLinkTypeInternal);
    REQUIRE(h.stats.last_query_protection == cdm::kProtectionHDCP);

    h11->RequestStorageId(7);
    REQUIRE(wait_for([&] { return h.stats.storage_id_calls >= 1; }));
    REQUIRE(h.stats.last_storage_id_version == 7);
    REQUIRE(h.stats.last_storage_id == nullptr);
    REQUIRE(h.stats.last_storage_id_size == 0);

    h11->EnableOutputProtection(1);
    h11->OnDeferredInitializationDone(cdm::kStreamTypeVideo, cdm::kSuccess);
    h11->ReportMetrics(cdm::kSdkVersion, 123);
    h11->OnExpirationChange("sid", 3, 500.0);

    /* Legacy errors and message overloads. */
    h7->OnLegacySessionError("sid", 3, cdm::kUnknownError7, 1, "e", 1);
    h8->OnLegacySessionError("sid", 3, cdm::kUnknownError8, 1, "e", 1);
    h7->OnSessionMessage("legacy-sid", 10, cdm::kLicenseRequest, "abc", 3, "url", 3);
    REQUIRE(!h.capture.messages.empty());
    REQUIRE(h.capture.messages.back().sid == "legacy-sid");
    REQUIRE(h.capture.messages.back().type == 0);
    REQUIRE(std::string(h.capture.messages.back().data.begin(),
                        h.capture.messages.back().data.end()) == "abc");

    /* All key status wire mappings, including an unknown future status. */
    const uint8_t k1[] = {1};
    const uint8_t k2[] = {2};
    const uint8_t k3[] = {3};
    const uint8_t k4[] = {4};
    const uint8_t k5[] = {5};
    const uint8_t k6[] = {6};
    const uint8_t k7[] = {7};
    const uint8_t k8[] = {8};
    cdm::KeyInformation keys[8] = {
        {k1, 1, cdm::kUsable, 0},
        {k2, 1, cdm::kExpired, 0},
        {k3, 1, cdm::kReleased, 0},
        {k4, 1, cdm::kOutputRestricted, 0},
        {k5, 1, cdm::kOutputDownscaled, 0},
        {k6, 1, cdm::kStatusPending, 0},
        {k7, 1, cdm::kInternalError, 0},
        {k8, 1, static_cast<cdm::KeyStatus>(99), 0},
    };
    h11->OnSessionKeysChange("key-sid", 7, true, keys, 8);
    REQUIRE(h.capture.keys.size() == 1);
    std::vector<int> states;
    for (const auto &k : h.capture.keys[0].second) states.push_back(k.state);
    REQUIRE(states == std::vector<int>({kKeyUsable, kKeyExpired, kKeyReleased,
                                        kKeyOutputRestricted, kKeyOutputDownscaled,
                                        kKeyPending, kKeyInternalError, kKeyInternalError}));

    /* Empty key list is valid too. */
    h11->OnSessionKeysChange("key-sid", 7, false, nullptr, 0);
    REQUIRE(h.capture.keys.size() == 2);
    REQUIRE(h.capture.keys[1].second.empty());

    h10->OnSessionClosed("closed-sid", 10);
    REQUIRE(h.capture.closed.back() == "closed-sid");

    /* Unknown promise callbacks must be ignored safely. */
    h11->OnResolveKeyStatusPromise(9999, cdm::kUsable);
    h11->OnResolvePromise(9999);
    h11->OnResolveNewSessionPromise(9999, "ghost", 5);
    h11->OnResolveNewSessionPromise(9999, nullptr, 0);
}

TEST_CASE("Runtime FileIO lifecycle and sanitization", "[cdm_runtime]") {
    Harness h;
    RuntimePtr rt = open_or_fail(h);
    auto *h11 = static_cast<cdm::Host11 *>(rt->host_interface(11));

    RecordingFileClient client;
    rt->set_module_version(7);
    REQUIRE(h11->CreateFileIO(&client) == nullptr);

    rt->set_module_version(11);
    cdm::FileIO *file = h11->CreateFileIO(&client);
    REQUIRE(file != nullptr);

    const char name[] = "../a b/c";
    file->Open(name, sizeof(name) - 1);
    REQUIRE(client.wait_open());
    REQUIRE(client.last_open == cdm::FileIOClient::Status::kSuccess);

    /* Missing file reads as empty success. */
    file->Read();
    REQUIRE(client.wait_read(1));
    REQUIRE(client.last_read == cdm::FileIOClient::Status::kSuccess);
    REQUIRE(client.read_data.empty());

    const uint8_t payload[] = {'h', 'e', 'l', 'l', 'o'};
    file->Write(payload, sizeof(payload));
    REQUIRE(client.wait_write(1));
    REQUIRE(client.last_write == cdm::FileIOClient::Status::kSuccess);
    std::string path = h.temp.path() + "/test.system/.._a_b_c";
    REQUIRE(access(path.c_str(), R_OK) == 0);

    file->Read();
    REQUIRE(client.wait_read(2));
    REQUIRE(client.read_data == std::vector<uint8_t>({'h', 'e', 'l', 'l', 'o'}));

    file->Write(nullptr, 0);
    REQUIRE(client.wait_write(2));
    REQUIRE(client.last_write == cdm::FileIOClient::Status::kSuccess);
    REQUIRE(access(path.c_str(), F_OK) != 0);

    file->Read();
    REQUIRE(client.wait_read(3));
    REQUIRE(client.read_data.empty());

    file->Close();
    /* Let the task thread delete the FileIO object before teardown. */
    std::this_thread::sleep_for(20ms);
}

TEST_CASE("Runtime decrypt input mapping and failures", "[cdm_runtime]") {
    Harness h;
    h.cfg.decrypt_output = {7, 8, 9};
    RuntimePtr rt = open_or_fail(h);
    auto *h11 = static_cast<cdm::Host11 *>(rt->host_interface(11));

    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) == 0);

    /* Encrypted video sample with all fields populated. */
    const uint8_t kid[] = {0x99, 0x88};
    const uint8_t iv[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint32_t subs[] = {1, 1};
    const uint8_t data[] = {0xde, 0xad};
    SampleDescriptor sample = {};
    sample.scheme = 1;
    sample.key_id = kid;
    sample.key_id_len = sizeof(kid);
    sample.iv = iv;
    sample.iv_len = sizeof(iv);
    sample.subsamples = subs;
    sample.subsample_count = 1;
    sample.crypt_blocks = 3;
    sample.skip_blocks = 2;
    sample.pts_us = 1234;

    uint8_t *out = nullptr;
    uint32_t out_size = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out != nullptr);
    REQUIRE(out_size == 3);
    REQUIRE(out[0] == 7);
    REQUIRE(out[1] == 8);
    REQUIRE(out[2] == 9);
    REQUIRE(h.stats.last_stream_type == cdm::kStreamTypeVideo);
    REQUIRE(h.stats.last_scheme == cdm::EncryptionScheme::kCenc);
    REQUIRE(h.stats.last_key_id == std::vector<uint8_t>({0x99, 0x88}));
    REQUIRE(h.stats.last_iv == std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8}));
    REQUIRE(h.stats.last_iv_size == sizeof(iv));
    REQUIRE(h.stats.last_subsamples.size() == 1);
    REQUIRE(h.stats.last_subsamples[0].clear_bytes == 1);
    REQUIRE(h.stats.last_subsamples[0].cipher_bytes == 1);
    REQUIRE(h.stats.last_pattern.crypt_byte_block == 3);
    REQUIRE(h.stats.last_pattern.skip_byte_block == 2);
    REQUIRE(h.stats.last_timestamp == 1234);
    free(out);

    /* Audio uses the audio stream type; cbcs reaches the module unchanged here. */
    sample.scheme = 2;
    sample.iv = nullptr;
    sample.iv_len = 0;
    sample.subsample_count = 0;
    sample.subsamples = nullptr;
    REQUIRE(rt->decrypt(0, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(h.stats.last_stream_type == cdm::kStreamTypeAudio);
    REQUIRE(h.stats.last_scheme == cdm::EncryptionScheme::kCbcs);
    REQUIRE(h.stats.last_iv_size == 16);
    REQUIRE(h.stats.last_iv.empty());
    free(out);

    /* Clear sample without key ID falls back to the usable key from keys event. */
    sample.scheme = 0;
    sample.key_id = nullptr;
    sample.key_id_len = 0;
    sample.iv = iv;
    sample.iv_len = sizeof(iv);
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(h.stats.last_key_id == std::vector<uint8_t>({0xaa, 0xbb, 0xcc, 0xdd}));
    REQUIRE(h.stats.last_scheme == cdm::EncryptionScheme::kUnencrypted);
    free(out);

    /* Empty output is still a valid successful result. */
    h.cfg.decrypt_output.clear();
    sample.scheme = 1;
    sample.key_id = kid;
    sample.key_id_len = sizeof(kid);
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out != nullptr);
    REQUIRE(out_size == 0);
    free(out);
    h.cfg.decrypt_output = {7, 8, 9};

    h.cfg.decrypt_status = cdm::kDecryptError;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) ==
            static_cast<int>(cdm::kDecryptError));
    h.cfg.decrypt_status = cdm::kNoKey;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) ==
            static_cast<int>(cdm::kNoKey));
    h.cfg.decrypt_status = cdm::kSuccess;
    h.cfg.decrypt_has_buffer = false;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) ==
            static_cast<int>(cdm::kDecryptError));
    h.cfg.decrypt_has_buffer = true;

    /* Non-usable key change clears the fallback key list. */
    static const uint8_t usable_key[] = {0xaa, 0xbb, 0xcc, 0xdd};
    cdm::KeyInformation expired = {};
    expired.key_id = usable_key;
    expired.key_id_size = sizeof(usable_key);
    expired.status = cdm::kExpired;
    h11->OnSessionKeysChange("stub-session", 12, false, &expired, 1);
    sample.scheme = 0;
    sample.key_id = nullptr;
    sample.key_id_len = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(h.stats.last_key_id.empty());
    free(out);
}

TEST_CASE("Runtime close closes every session", "[cdm_runtime]") {
    Harness h;
    h.cfg.session_id = "close-1";
    RuntimePtr rt = open_or_fail(h);
    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    h.cfg.session_id = "close-2";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    rt.reset();
    REQUIRE(h.stats.close_session_calls == 2);
    REQUIRE(h.stats.destroy_calls == 1);
    REQUIRE(h.capture.closed.size() >= 2);
}
