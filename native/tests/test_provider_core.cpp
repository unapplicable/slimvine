// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "atl_drm_provider.h"
#include "provider_core.h"
#include "support/fake_module.h"
#include "support/test_env.h"

using namespace slimvine;
using namespace slimvine_test;

namespace {

FakeConfig g_cfg;
FakeStats g_stats;
FakeBackend g_backend{g_cfg, g_stats};

const ModuleBackend &test_backend_ref() { return g_backend; }

const ProviderDescriptor g_descriptor = {
    "slimvine-test",
    "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee",
    "test.system",
    "TestVendor",
    "1.2.3",
    "test provider",
    "AESCTR",
    "aaaabbbbccccddddeeeeeeeeeeeeeeee",
    42,
    test_backend_ref,
};

struct EventCapture {
    std::mutex mu;
    int calls = 0;
    int event = -1;
    std::string sid;
    void *user_seen = nullptr;

    static void callback(void *user, int32_t ev, const uint8_t *sid, size_t sid_len) {
        auto *self = static_cast<EventCapture *>(user);
        std::lock_guard<std::mutex> lock(self->mu);
        self->calls++;
        self->event = ev;
        self->sid.assign(reinterpret_cast<const char *>(sid), sid_len);
        self->user_seen = user;
    }
};

struct Fixture {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    const atl_drm_provider *provider = nullptr;
    void *inst = nullptr;
    uint8_t sid[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

    Fixture() {
        g_cfg = FakeConfig();
        g_stats = FakeStats();
        provider = atl_drm_provider_get(ATL_DRM_ABI_VERSION);
        REQUIRE(provider != nullptr);
    }
    ~Fixture() {
        if (inst) provider->destroy_fn(inst);
    }
    void create() {
        char err[256] = "";
        inst = provider->create_fn(g_descriptor.uuid, err, sizeof(err));
        INFO("create error: " << err);
        REQUIRE(inst != nullptr);
    }
    void open_session() {
        char err[128] = "";
        REQUIRE(provider->open_session_fn(inst, sid, sizeof(sid), err, sizeof(err)) == 0);
    }
    std::vector<uint8_t> key_request(int key_type = 1, const char *mime = "video/mp4",
                                     const char *init_type = "cenc")
    {
        (void) init_type;
        uint8_t init[] = {1, 2, 3};
        uint8_t *out = nullptr;
        size_t out_len = 0;
        char err[256] = "";
        int rc = provider->get_key_request_fn(inst, sid, sizeof(sid), init, sizeof(init), mime,
                                              key_type, nullptr, err, sizeof(err), &out, &out_len);
        INFO("get_key_request error: " << err);
        REQUIRE(rc == 0);
        REQUIRE(out != nullptr);
        std::vector<uint8_t> result(out, out + out_len);
        provider->free_bytes_fn(inst, out);
        return result;
    }
    void license(const std::vector<uint8_t> &response = {1, 2, 3, 4}) {
        uint8_t *out = nullptr;
        size_t out_len = 0;
        char err[256] = "";
        int rc = provider->provide_key_response_fn(inst, sid, sizeof(sid), response.data(),
                                                   response.size(), err, sizeof(err), &out, &out_len);
        INFO("provide_key_response error: " << err);
        REQUIRE(rc == 0);
        REQUIRE(out == nullptr);
        REQUIRE(out_len == 0);
    }
};

} // namespace

namespace slimvine {
const ProviderDescriptor &slimvine_provider_descriptor() { return g_descriptor; }
} // namespace slimvine

TEST_CASE("Provider ABI entry point and descriptor", "[provider_core]") {
    REQUIRE(atl_drm_provider_get(0) == nullptr);
    REQUIRE(atl_drm_provider_get(999) == nullptr);
    const atl_drm_provider *p = atl_drm_provider_get(ATL_DRM_ABI_VERSION);
    REQUIRE(p != nullptr);
    REQUIRE(p->abi_version == ATL_DRM_ABI_VERSION);
    REQUIRE(p->struct_size >= ATL_DRM_PROVIDER_V1_SIZE);
    REQUIRE(std::string(p->name) == "slimvine-test");
    REQUIRE(p->probe_fn != nullptr);
    REQUIRE(p->create_fn != nullptr);
    REQUIRE(p->destroy_fn != nullptr);
    REQUIRE(p->open_session_fn != nullptr);
    REQUIRE(p->close_session_fn != nullptr);
    REQUIRE(p->get_key_request_fn != nullptr);
    REQUIRE(p->provide_key_response_fn != nullptr);
    REQUIRE(p->query_key_status_fn != nullptr);
    REQUIRE(p->remove_keys_fn != nullptr);
    REQUIRE(p->decrypt_fn != nullptr);
    REQUIRE(p->free_bytes_fn != nullptr);
    REQUIRE(p->set_log_fn != nullptr);
    REQUIRE(p->set_event_callback_fn != nullptr);
    REQUIRE(p->last_key_request_type_fn != nullptr);
}

TEST_CASE("Provider probe validates UUID and reports capabilities", "[provider_core]") {
    Fixture f;
    atl_drm_caps caps;
    memset(&caps, 0, sizeof(caps));
    REQUIRE(f.provider->probe_fn(nullptr, &caps) == ATL_DRM_ERR_UNSUPPORTED);
    REQUIRE(f.provider->probe_fn(g_descriptor.uuid, nullptr) == ATL_DRM_ERR_UNSUPPORTED);
    REQUIRE(f.provider->probe_fn("00000000-0000-0000-0000-000000000000", &caps) ==
            ATL_DRM_ERR_UNSUPPORTED);

    /* Case-insensitive UUID match and full caps. */
    std::string upper = g_descriptor.uuid;
    for (char &c : upper) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    g_cfg.drm_type = "TEST_DRM";
    g_cfg.svp_version = 30;
    g_cfg.secure_video = true;
    REQUIRE(f.provider->probe_fn(upper.c_str(), &caps) == 0);
    REQUIRE(caps.struct_size == sizeof(caps));
    REQUIRE(caps.abi_version == ATL_DRM_ABI_VERSION);
    REQUIRE(std::string(caps.provider) == "slimvine-test");
    REQUIRE(std::string(caps.uuid) == g_descriptor.uuid);
    REQUIRE(caps.max_security_level == 5);
    REQUIRE(std::string(caps.security_level) == "L1");
    REQUIRE(std::string(caps.vendor) == "TestVendor");
    REQUIRE(std::string(caps.version) == "1.2.3");
    REQUIRE(std::string(caps.description) == "test provider");
    REQUIRE(std::string(caps.algorithms) == "AESCTR");
    REQUIRE(std::string(caps.system_id) == g_descriptor.system_id);
    REQUIRE(caps.device_unique_id_len == 32);
    REQUIRE(memcmp(caps.device_unique_id, "slimvine", 8) == 0);
    REQUIRE(std::string(caps.drm_type) == "TEST_DRM");
    REQUIRE(caps.svp_version == 30);
    REQUIRE((caps.flags & ATL_DRM_CAP_SECURE_PIPELINE) != 0);
    REQUIRE(caps.priority == 42);

    /* Clear-output backend does not set the secure-pipeline flag. */
    g_cfg.secure_video = false;
    g_cfg.svp_version = 31;
    REQUIRE(f.provider->probe_fn(g_descriptor.uuid, &caps) == 0);
    REQUIRE(caps.flags == 0);
    REQUIRE(caps.svp_version == 31);

    /* Unavailable backend is reported as unsupported. */
    g_cfg.available = false;
    REQUIRE(f.provider->probe_fn(g_descriptor.uuid, &caps) != 0);
}

TEST_CASE("Provider create, session lifecycle and key-request validation", "[provider_core]") {
    Fixture f;
    char err[256] = "";
    REQUIRE(f.provider->create_fn("wrong-uuid", err, sizeof(err)) == nullptr);
    REQUIRE(std::string(err) == "slimvine: unsupported UUID");

    g_cfg.create_returns_null = true;
    g_cfg.create_error = "injected create failure";
    REQUIRE(f.provider->create_fn(g_descriptor.uuid, err, sizeof(err)) == nullptr);
    REQUIRE(std::string(err) == "injected create failure");
    g_cfg.create_returns_null = false;

    f.create();
    f.provider->destroy_fn(nullptr);

    REQUIRE(f.provider->open_session_fn(f.inst, nullptr, 0, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->open_session_fn(f.inst, f.sid, 0, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    f.open_session();

    /* Invalid request arguments and an existing-session request without renewal. */
    uint8_t *out = nullptr;
    size_t out_len = 0;
    uint8_t wrong_sid[16] = {9, 9, 9};
    REQUIRE(f.provider->get_key_request_fn(nullptr, f.sid, sizeof(f.sid), nullptr, 0,
                                           "video/mp4", 1, nullptr, err, sizeof(err), &out,
                                           &out_len) == ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->get_key_request_fn(f.inst, f.sid, 0, nullptr, 0, "video/mp4", 1, nullptr,
                                           err, sizeof(err), &out, &out_len) ==
            ATL_DRM_ERR_INVALID);

    g_cfg.key_request = "request-bytes";
    auto request = f.key_request(1, "video/mp4");
    REQUIRE(request == std::vector<uint8_t>({'r', 'e', 'q', 'u', 'e', 's', 't', '-', 'b', 'y', 't',
                                              'e', 's'}));
    REQUIRE(f.provider->last_key_request_type_fn(f.inst, f.sid, sizeof(f.sid)) ==
            ATL_DRM_REQUEST_INITIAL);
    REQUIRE(f.provider->last_key_request_type_fn(f.inst, wrong_sid, sizeof(wrong_sid)) ==
            ATL_DRM_REQUEST_INITIAL);
    REQUIRE(f.provider->last_key_request_type_fn(f.inst, nullptr, 0) ==
            ATL_DRM_REQUEST_INITIAL);

    g_cfg.session_id = "session-2";
    g_cfg.key_request = "offline-request";
    f.sid[0] = 1;
    f.open_session();
    auto offline = f.key_request(2, "application/octet-stream");
    REQUIRE(offline == std::vector<uint8_t>({'o', 'f', 'f', 'l', 'i', 'n', 'e', '-', 'r', 'e', 'q',
                                              'u', 'e', 's', 't'}));
    REQUIRE(g_stats.last_session_type == cdm::kPersistentLicense);

    g_cfg.session_id = "webm-session";
    g_cfg.key_request = "webm-request";
    f.sid[0] = 2;
    f.open_session();
    f.key_request(1, "video/webm");
    REQUIRE(g_stats.last_init_type == cdm::kWebM);

    /* Closing an existing session forwards to the CDM. */
    f.sid[0] = 1;
    f.provider->close_session_fn(f.inst, f.sid, sizeof(f.sid));
    REQUIRE(g_stats.close_session_calls == 1);
    REQUIRE(g_stats.last_close_sid == "session-2");
    f.provider->close_session_fn(f.inst, f.sid, sizeof(f.sid)); /* now unknown */
    f.provider->close_session_fn(f.inst, nullptr, 0);
    f.provider->close_session_fn(f.inst, f.sid, 0);
}

TEST_CASE("Provider handles create errors and missing key requests", "[provider_core]") {
    Fixture f;
    f.create();
    f.open_session();
    char err[256] = "";
    uint8_t *out = nullptr;
    size_t out_len = 0;

    g_cfg.create_ok = false;
    REQUIRE(f.provider->get_key_request_fn(f.inst, f.sid, sizeof(f.sid), nullptr, 0, "video/mp4",
                                           1, nullptr, err, sizeof(err), &out, &out_len) != 0);
    REQUIRE(std::string(err).find("fake-rejected") != std::string::npos);
    g_cfg.create_ok = true;

    g_cfg.key_request = "";
    REQUIRE(f.provider->get_key_request_fn(f.inst, f.sid, sizeof(f.sid), nullptr, 0, "video/mp4",
                                           1, nullptr, err, sizeof(err), &out, &out_len) != 0);
    REQUIRE(std::string(err) == "CDM produced no key request");

    /* A session already created but with no pending renewal rejects another request. */
    REQUIRE(f.provider->get_key_request_fn(f.inst, f.sid, sizeof(f.sid), nullptr, 0, "video/mp4",
                                           1, nullptr, err, sizeof(err), &out, &out_len) != 0);
    REQUIRE(std::string(err) == "slimvine: no pending renewal for session");
}

TEST_CASE("Provider provide_key_response, query and remove keys", "[provider_core]") {
    Fixture f;
    f.create();
    f.open_session();
    g_cfg.key_request = "request";
    f.key_request();
    f.license();

    REQUIRE(g_stats.update_session_calls == 1);
    REQUIRE(g_stats.last_update_data == std::vector<uint8_t>({1, 2, 3, 4}));

    /* Invalid/unknown session error paths. */
    char err[256] = "";
    uint8_t *out = nullptr;
    size_t out_len = 0;
    uint8_t response[] = {1};
    uint8_t wrong_sid[16] = {8, 8};
    REQUIRE(f.provider->provide_key_response_fn(nullptr, f.sid, sizeof(f.sid), response,
                                                sizeof(response), err, sizeof(err), &out,
                                                &out_len) == ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->provide_key_response_fn(f.inst, wrong_sid, sizeof(wrong_sid), response,
                                                sizeof(response), err, sizeof(err), &out,
                                                &out_len) == ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->provide_key_response_fn(f.inst, f.sid, 0, response, sizeof(response), err,
                                                sizeof(err), &out, &out_len) ==
            ATL_DRM_ERR_INVALID);

    g_cfg.update_ok = false;
    REQUIRE(f.provider->provide_key_response_fn(f.inst, f.sid, sizeof(f.sid), response,
                                                sizeof(response), err, sizeof(err), &out,
                                                &out_len) != 0);
    REQUIRE(std::string(err).find("fake-rejected") != std::string::npos);
    g_cfg.update_ok = true;

    REQUIRE(f.provider->query_key_status_fn(f.inst, f.sid, sizeof(f.sid), nullptr, 0, err,
                                            sizeof(err)) == ATL_DRM_ERR_INVALID);
    char status[256] = "";
    REQUIRE(f.provider->query_key_status_fn(f.inst, f.sid, sizeof(f.sid), status, sizeof(status),
                                            err, sizeof(err)) == 0);
    REQUIRE(std::string(status).find("LicenseDurationRemaining=2147483647") != std::string::npos);

    REQUIRE(f.provider->remove_keys_fn(nullptr, f.sid, sizeof(f.sid)) == ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->remove_keys_fn(f.inst, nullptr, 0) == ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->remove_keys_fn(f.inst, wrong_sid, sizeof(wrong_sid)) == 0);
    REQUIRE(g_stats.remove_session_calls == 0);
    REQUIRE(f.provider->remove_keys_fn(f.inst, f.sid, sizeof(f.sid)) == 0);
    REQUIRE(g_stats.remove_session_calls == 1);
}

TEST_CASE("Provider renewal message dispatch and request type", "[provider_core]") {
    SECTION("type-1 renewal") {
        Fixture f;
        EventCapture capture;
        f.create();
        f.provider->set_event_callback_fn(f.inst, EventCapture::callback, &capture);
        f.open_session();
        g_cfg.key_request = "initial";
        f.key_request();
        g_cfg.renewal_data = "renewal-bytes";
        g_cfg.emit_renewal_on_update = true;
        f.license();
        REQUIRE(capture.calls == 1);
        REQUIRE(capture.event == ATL_DRM_EVENT_KEY_REQUIRED);
        REQUIRE(capture.sid.size() == sizeof(f.sid));
        REQUIRE(memcmp(capture.sid.data(), f.sid, sizeof(f.sid)) == 0);
        REQUIRE(capture.user_seen == &capture);

        /* The stored type-1 message is returned as a renewal request exactly once. */
        auto renewal = f.key_request();
        REQUIRE(renewal == std::vector<uint8_t>({'r', 'e', 'n', 'e', 'w', 'a', 'l', '-', 'b',
                                                  'y', 't', 'e', 's'}));
        REQUIRE(f.provider->last_key_request_type_fn(f.inst, f.sid, sizeof(f.sid)) ==
                ATL_DRM_REQUEST_RENEWAL);
        g_cfg.emit_renewal_on_update = false;
        f.license();

        char err[256] = "";
        uint8_t *out = nullptr;
        size_t out_len = 0;
        REQUIRE(f.provider->get_key_request_fn(f.inst, f.sid, sizeof(f.sid), nullptr, 0,
                                               "video/mp4", 1, nullptr, err, sizeof(err), &out,
                                               &out_len) != 0);
        REQUIRE(std::string(err) == "slimvine: no pending renewal for session");
        f.provider->set_event_callback_fn(f.inst, nullptr, nullptr);
    }

    SECTION("message type 0 is not a renewal event") {
        Fixture f2;
        EventCapture capture2;
        f2.create();
        f2.provider->set_event_callback_fn(f2.inst, EventCapture::callback, &capture2);
        f2.open_session();
        g_cfg.key_request = "initial";
        f2.key_request();
        g_cfg.renewal_type = 0;
        g_cfg.emit_renewal_on_update = true;
        f2.license();
        REQUIRE(capture2.calls == 0);
        REQUIRE(capture2.event == -1);
        f2.provider->set_event_callback_fn(f2.inst, nullptr, nullptr);
    }
}

TEST_CASE("Provider decrypt mapping, output modes and validation", "[provider_core]") {
    Fixture f;
    f.create();
    f.open_session();
    g_cfg.key_request = "request";
    f.key_request();
    f.license();

    atl_drm_decrypt_result result;
    char err[256] = "";
    atl_drm_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.struct_size = sizeof(sample);
    sample.abi_version = ATL_DRM_ABI_VERSION;
    sample.sid = f.sid;
    sample.sid_len = sizeof(f.sid);
    sample.video = 1;
    sample.mode = ATL_DRM_CRYPTO_UNENCRYPTED;
    const uint8_t data[] = {0x10, 0x20, 0x30};
    sample.data = data;
    sample.data_len = sizeof(data);

    g_cfg.decrypt_output = {0xaa, 0xbb};
    REQUIRE(f.provider->decrypt_fn(nullptr, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->decrypt_fn(f.inst, nullptr, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, nullptr, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);

    /* Unknown session. */
    uint8_t wrong_sid[16] = {7, 7};
    sample.sid = wrong_sid;
    sample.sid_len = sizeof(wrong_sid);
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.sid = f.sid;
    sample.sid_len = sizeof(f.sid);

    /* cbcs is unsupported. */
    sample.mode = ATL_DRM_CRYPTO_AES_CBC;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_UNSUPPORTED);
    REQUIRE(std::string(err).find("cbcs") != std::string::npos);
    sample.mode = ATL_DRM_CRYPTO_UNENCRYPTED;

    /* Clear-output video returns CLEAR; clear sample uses cenc scheme with one subsample. */
    g_cfg.secure_video = true;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_SECURE_PIPELINE);
    REQUIRE(std::string(result.drm_type) == "TEST_DRM");
    REQUIRE(result.svp_version == 30);
    REQUIRE(result.data_len == 2);
    REQUIRE(result.data[0] == 0xaa);
    REQUIRE(result.data[1] == 0xbb);
    REQUIRE(g_stats.last_scheme == cdm::EncryptionScheme::kCenc);
    REQUIRE(g_stats.last_subsamples.size() == 1);
    REQUIRE(g_stats.last_subsamples[0].clear_bytes == sizeof(data));
    REQUIRE(g_stats.last_subsamples[0].cipher_bytes == 0);
    REQUIRE(g_stats.last_timestamp == 0);
    f.provider->free_bytes_fn(f.inst, result.data);

    /* Audio video flag off forces CLEAR output. */
    sample.video = 0;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_CLEAR);
    f.provider->free_bytes_fn(f.inst, result.data);
    sample.video = 1;

    /* Clear backend makes video CLEAR too. */
    g_cfg.secure_video = false;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_CLEAR);
    f.provider->free_bytes_fn(f.inst, result.data);
    g_cfg.secure_video = true;

    /* Empty data path also takes the clear subsample branch. */
    sample.data_len = 0;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) == 0);
    f.provider->free_bytes_fn(f.inst, result.data);
    sample.data_len = sizeof(data);

    /* Encrypted sample mapping and validation. */
    const uint8_t key[] = {0x44, 0x55};
    const uint8_t iv[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const int32_t clear[] = {1};
    const int32_t enc[] = {2};
    sample.mode = ATL_DRM_CRYPTO_AES_CTR;
    sample.key = key;
    sample.key_len = sizeof(key);
    sample.iv = iv;
    sample.iv_len = sizeof(iv);
    sample.clear_bytes = clear;
    sample.enc_bytes = enc;
    sample.num_subsamples = 1;
    sample.crypt_blocks = 2;
    sample.skip_blocks = 1;
    sample.pts_us = 999;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(g_stats.last_key_id == std::vector<uint8_t>({0x44, 0x55}));
    REQUIRE(g_stats.last_iv.size() == 16);
    REQUIRE(g_stats.last_iv[0] == 1);
    REQUIRE(g_stats.last_iv[15] == 0);
    REQUIRE(g_stats.last_subsamples.size() == 1);
    REQUIRE(g_stats.last_subsamples[0].clear_bytes == 1);
    REQUIRE(g_stats.last_subsamples[0].cipher_bytes == 2);
    REQUIRE(g_stats.last_pattern.crypt_byte_block == 2);
    REQUIRE(g_stats.last_pattern.skip_byte_block == 1);
    REQUIRE(g_stats.last_timestamp == 0);
    f.provider->free_bytes_fn(f.inst, result.data);

    sample.num_subsamples = 0;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.num_subsamples = 4097;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.num_subsamples = 1;
    sample.clear_bytes = nullptr;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.clear_bytes = clear;
    sample.enc_bytes = nullptr;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.enc_bytes = enc;
    const int32_t negative_clear[] = {-1};
    sample.clear_bytes = negative_clear;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    const int32_t negative_enc[] = {-1};
    sample.clear_bytes = clear;
    sample.enc_bytes = negative_enc;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    sample.enc_bytes = enc;
    const int32_t bad_cover[] = {1};
    sample.enc_bytes = bad_cover;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_INVALID);
    REQUIRE(std::string(err).find("subsamples cover") != std::string::npos);
    sample.enc_bytes = enc;

    /* Decrypt failure propagation. */
    g_cfg.decrypt_status = cdm::kDecryptError;
    REQUIRE(f.provider->decrypt_fn(f.inst, &sample, &result, err, sizeof(err)) ==
            ATL_DRM_ERR_DECRYPT);
    REQUIRE(std::string(err).find("cdm decrypt failed rc=4") != std::string::npos);
    REQUIRE(result.data == nullptr);
    g_cfg.decrypt_status = cdm::kSuccess;

    /* free_bytes_fn accepts null and no-op log hook does not fail. */
    f.provider->free_bytes_fn(f.inst, nullptr);
    f.provider->set_log_fn(f.inst, nullptr, nullptr);
}
