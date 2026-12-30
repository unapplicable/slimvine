// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "atl_drm_provider.h"
#include "support/test_env.h"

#ifndef SLIMVINE_WV_V8_PROVIDER_PATH
#error "SLIMVINE_WV_V8_PROVIDER_PATH must point to the host test provider"
#endif
#ifndef SLIMVINE_WV_V11_PROVIDER_PATH
#error "SLIMVINE_WV_V11_PROVIDER_PATH must point to the host test provider"
#endif
#ifndef SLIMVINE_PR_PROVIDER_PATH
#error "SLIMVINE_PR_PROVIDER_PATH must point to the host test provider"
#endif
#ifndef SLIMVINE_WV_PROBE_PATH
#error "SLIMVINE_WV_PROBE_PATH must point to the host test probe"
#endif
#ifndef SLIMVINE_PR_PROBE_PATH
#error "SLIMVINE_PR_PROBE_PATH must point to the host test probe"
#endif

using namespace slimvine_test;

namespace {

const char *kWidevineUuid = "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed";
const char *kPlayReadyUuid = "9a04f079-9840-4286-ab92-e65be0885f95";

struct ProviderHandle {
    void *library = nullptr;
    const atl_drm_provider *p = nullptr;
    void *inst = nullptr;
    uint8_t sid[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

    explicit ProviderHandle(const char *path) {
        library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!library) {
            FAIL("dlopen " << path << ": " << dlerror());
        }
        void *symbol = dlsym(library, "atl_drm_provider_get");
        REQUIRE(symbol != nullptr);
        using GetFn = const atl_drm_provider *(*)(uint32_t);
        GetFn get = nullptr;
        memcpy(&get, &symbol, sizeof(get));
        REQUIRE(get(0) == nullptr);
        p = get(ATL_DRM_ABI_VERSION);
        REQUIRE(p != nullptr);
    }
    ~ProviderHandle() {
        if (p && inst) p->destroy_fn(inst);
        if (library) dlclose(library);
    }

    void create(const char *uuid) {
        char err[256] = "";
        inst = p->create_fn(uuid, err, sizeof(err));
        INFO("create error: " << err);
        REQUIRE(inst != nullptr);
    }

    void destroy() {
        if (inst && p) {
            p->destroy_fn(inst);
            inst = nullptr;
        }
    }

    void open_session() {
        char err[128] = "";
        REQUIRE(p->open_session_fn(inst, sid, sizeof(sid), err, sizeof(err)) == 0);
    }

    std::vector<uint8_t> key_request(const char *mime = "video/mp4", int key_type = 1) {
        uint8_t init[] = {1, 2, 3};
        uint8_t *out = nullptr;
        size_t out_len = 0;
        char err[256] = "";
        REQUIRE(p->get_key_request_fn(inst, sid, sizeof(sid), init, sizeof(init), mime, key_type,
                                      nullptr, err, sizeof(err), &out, &out_len) == 0);
        REQUIRE(out != nullptr);
        std::vector<uint8_t> result(out, out + out_len);
        p->free_bytes_fn(inst, out);
        return result;
    }

    void license(const std::vector<uint8_t> &response = {9, 8, 7}) {
        uint8_t *out = nullptr;
        size_t out_len = 0;
        char err[256] = "";
        REQUIRE(p->provide_key_response_fn(inst, sid, sizeof(sid), response.data(), response.size(),
                                           err, sizeof(err), &out, &out_len) == 0);
        REQUIRE(out == nullptr);
        REQUIRE(out_len == 0);
    }
};

struct EventCapture {
    std::mutex mu;
    int calls = 0;
    int event = -1;
    std::string sid;
    static void callback(void *user, int32_t ev, const uint8_t *sid, size_t len) {
        auto *self = static_cast<EventCapture *>(user);
        std::lock_guard<std::mutex> lock(self->mu);
        self->calls++;
        self->event = ev;
        self->sid.assign(reinterpret_cast<const char *>(sid), len);
    }
};

atl_drm_caps probe_caps(ProviderHandle &h, const char *uuid) {
    atl_drm_caps caps;
    memset(&caps, 0, sizeof(caps));
    REQUIRE(h.p->probe_fn(uuid, &caps) == 0);
    return caps;
}

int run_probe(const char *probe_path, const char *provider_path, std::string *output = nullptr) {
    std::string command = std::string("\"") + probe_path + "\" \"" + provider_path + "\" 2>&1";
    FILE *pipe = popen(command.c_str(), "r");
    REQUIRE(pipe != nullptr);
    std::string text;
    char buffer[512];
    while (fgets(buffer, sizeof(buffer), pipe)) text += buffer;
    int status = pclose(pipe);
    if (output) *output = text;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

} // namespace

TEST_CASE("Widevine v8 plugin integration boundary", "[integration]") {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    ProviderHandle h(SLIMVINE_WV_V8_PROVIDER_PATH);
    REQUIRE(std::string(h.p->name) == "slimvine-wv");

    atl_drm_caps caps = probe_caps(h, kWidevineUuid);
    REQUIRE(std::string(caps.provider) == "slimvine-wv");
    REQUIRE(std::string(caps.uuid) == kWidevineUuid);
    REQUIRE(caps.max_security_level == 5);
    REQUIRE(std::string(caps.security_level) == "L1");
    REQUIRE(std::string(caps.drm_type) == "WIDEVINE_MODULAR");
    REQUIRE(caps.svp_version == 30);
    REQUIRE((caps.flags & ATL_DRM_CAP_SECURE_PIPELINE) != 0);
    REQUIRE(caps.priority == 10);
    REQUIRE(h.p->probe_fn(kPlayReadyUuid, &caps) == ATL_DRM_ERR_UNSUPPORTED);

    h.create(kWidevineUuid);
    h.open_session();
    auto request = h.key_request();
    REQUIRE(request == std::vector<uint8_t>({'s', 't', 'u', 'b', '-', 'r', 'e', 'q', 'u', 'e',
                                              's', 't'}));
    REQUIRE(h.p->last_key_request_type_fn(h.inst, h.sid, sizeof(h.sid)) ==
            ATL_DRM_REQUEST_INITIAL);
    h.license();

    atl_drm_decrypt_result result;
    char err[256] = "";
    atl_drm_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.struct_size = sizeof(sample);
    sample.abi_version = ATL_DRM_ABI_VERSION;
    sample.sid = h.sid;
    sample.sid_len = sizeof(h.sid);
    sample.video = 1;
    sample.mode = ATL_DRM_CRYPTO_AES_CTR;
    const uint8_t key[] = {1, 2};
    const uint8_t iv[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const int32_t clear[] = {1};
    const int32_t enc[] = {1};
    const uint8_t data[] = {0xca, 0xfe};
    sample.key = key;
    sample.key_len = sizeof(key);
    sample.iv = iv;
    sample.iv_len = sizeof(iv);
    sample.clear_bytes = clear;
    sample.enc_bytes = enc;
    sample.num_subsamples = 1;
    sample.data = data;
    sample.data_len = sizeof(data);

    REQUIRE(h.p->decrypt_fn(h.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_SECURE_PIPELINE);
    REQUIRE(std::string(result.drm_type) == "WIDEVINE_MODULAR");
    REQUIRE(result.svp_version == 30);
    REQUIRE(result.data_len == sizeof(data));
    REQUIRE(memcmp(result.data, data, sizeof(data)) == 0);
    h.p->free_bytes_fn(h.inst, result.data);

    sample.video = 0;
    REQUIRE(h.p->decrypt_fn(h.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_CLEAR);
    h.p->free_bytes_fn(h.inst, result.data);

    REQUIRE(h.p->remove_keys_fn(h.inst, h.sid, sizeof(h.sid)) == 0);
    h.p->close_session_fn(h.inst, h.sid, sizeof(h.sid));
    h.destroy();

    /* Renewal event and renewal request through the real plugin boundary. */
    scenario.set_value("renewal");
    h.create(kWidevineUuid);
    EventCapture capture;
    h.p->set_event_callback_fn(h.inst, EventCapture::callback, &capture);
    h.sid[0] = 33;
    h.open_session();
    h.key_request();
    h.license();
    REQUIRE(capture.calls == 1);
    REQUIRE(capture.event == ATL_DRM_EVENT_KEY_REQUIRED);
    REQUIRE(capture.sid.size() == sizeof(h.sid));
    REQUIRE(memcmp(capture.sid.data(), h.sid, sizeof(h.sid)) == 0);
    auto renewal = h.key_request();
    REQUIRE(renewal == std::vector<uint8_t>({'s', 't', 'u', 'b', '-', 'r', 'e', 'n', 'e', 'w',
                                              'a', 'l'}));
    REQUIRE(h.p->last_key_request_type_fn(h.inst, h.sid, sizeof(h.sid)) ==
            ATL_DRM_REQUEST_RENEWAL);
    h.license();
    h.p->set_event_callback_fn(h.inst, nullptr, nullptr);
    h.destroy();

    /* Empty-session promise with message-announced session id. */
    scenario.set_value("empty_promise_with_message");
    h.create(kWidevineUuid);
    h.sid[0] = 34;
    h.open_session();
    REQUIRE(h.key_request() == std::vector<uint8_t>({'s', 't', 'u', 'b', '-', 'r', 'e', 'q', 'u',
                                                      'e', 's', 't'}));
    h.destroy();

    /* Create failure surfaces an error. */
    scenario.set_value("create_fail");
    char create_err[256] = "";
    REQUIRE(h.p->create_fn(kWidevineUuid, create_err, sizeof(create_err)) == nullptr);
    REQUIRE(std::string(create_err).find("CreateCdmInstance") != std::string::npos);
    scenario.set_value(nullptr);
}

TEST_CASE("Widevine v11 plugin integration boundary", "[integration]") {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    ProviderHandle h(SLIMVINE_WV_V11_PROVIDER_PATH);
    atl_drm_caps caps = probe_caps(h, kWidevineUuid);
    REQUIRE(std::string(caps.provider) == "slimvine-wv");
    REQUIRE(std::string(caps.drm_type) == "WIDEVINE_MODULAR");
    REQUIRE(caps.svp_version == 40);
    REQUIRE((caps.flags & ATL_DRM_CAP_SECURE_PIPELINE) != 0);

    scenario.set_value("reject_v11"); /* fall back from interface 11 to 10 */
    h.create(kWidevineUuid);
    h.open_session();
    REQUIRE(h.key_request() == std::vector<uint8_t>({'s', 't', 'u', 'b', '-', 'r', 'e', 'q', 'u',
                                                      'e', 's', 't'}));
    h.license();
    atl_drm_decrypt_result result;
    char err[256] = "";
    atl_drm_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.struct_size = sizeof(sample);
    sample.abi_version = ATL_DRM_ABI_VERSION;
    sample.sid = h.sid;
    sample.sid_len = sizeof(h.sid);
    sample.video = 1;
    sample.mode = ATL_DRM_CRYPTO_AES_CTR;
    const int32_t clear[] = {1};
    const int32_t enc[] = {1};
    const uint8_t data[] = {0xaa, 0xbb};
    sample.clear_bytes = clear;
    sample.enc_bytes = enc;
    sample.num_subsamples = 1;
    sample.data = data;
    sample.data_len = sizeof(data);
    REQUIRE(h.p->decrypt_fn(h.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_SECURE_PIPELINE);
    REQUIRE(result.svp_version == 40);
    h.p->free_bytes_fn(h.inst, result.data);
    h.destroy();
}

TEST_CASE("PlayReady plugin integration boundary", "[integration]") {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar home{"HOME", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    ProviderHandle h(SLIMVINE_PR_PROVIDER_PATH);
    REQUIRE(std::string(h.p->name) == "slimvine-pr");

    atl_drm_caps caps = probe_caps(h, kPlayReadyUuid);
    REQUIRE(std::string(caps.provider) == "slimvine-pr");
    REQUIRE(std::string(caps.uuid) == kPlayReadyUuid);
    REQUIRE(caps.max_security_level == 5);
    REQUIRE(std::string(caps.security_level) == "L1");
    REQUIRE(std::string(caps.drm_type) == "PLAYREADY");
    REQUIRE(caps.svp_version == 30);
    REQUIRE(caps.flags == 0);
    REQUIRE(caps.priority == 9);
    REQUIRE(h.p->probe_fn(kWidevineUuid, &caps) == ATL_DRM_ERR_UNSUPPORTED);

    h.create(kPlayReadyUuid);
    h.open_session();
    REQUIRE(h.key_request() == std::vector<uint8_t>({'s', 't', 'u', 'b', '-', 'r', 'e', 'q', 'u',
                                                      'e', 's', 't'}));
    h.license();
    atl_drm_decrypt_result result;
    char err[256] = "";
    atl_drm_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.struct_size = sizeof(sample);
    sample.abi_version = ATL_DRM_ABI_VERSION;
    sample.sid = h.sid;
    sample.sid_len = sizeof(h.sid);
    sample.video = 1;
    sample.mode = ATL_DRM_CRYPTO_AES_CTR;
    const int32_t clear[] = {1};
    const int32_t enc[] = {1};
    const uint8_t data[] = {0x12, 0x34};
    sample.clear_bytes = clear;
    sample.enc_bytes = enc;
    sample.num_subsamples = 1;
    sample.data = data;
    sample.data_len = sizeof(data);
    REQUIRE(h.p->decrypt_fn(h.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_CLEAR);
    REQUIRE(std::string(result.drm_type) == "PLAYREADY");
    REQUIRE(result.svp_version == 30);
    REQUIRE(result.data_len == sizeof(data));
    REQUIRE(result.data[0] == data[0]);
    h.p->free_bytes_fn(h.inst, result.data);

    sample.video = 0;
    REQUIRE(h.p->decrypt_fn(h.inst, &sample, &result, err, sizeof(err)) == 0);
    REQUIRE(result.output_mode == ATL_DRM_OUTPUT_CLEAR);
    h.p->free_bytes_fn(h.inst, result.data);

    REQUIRE(h.p->remove_keys_fn(h.inst, h.sid, sizeof(h.sid)) == 0);
    h.p->close_session_fn(h.inst, h.sid, sizeof(h.sid));
    h.destroy();

    scenario.set_value("create_fail");
    char create_err[256] = "";
    REQUIRE(h.p->create_fn(kPlayReadyUuid, create_err, sizeof(create_err)) == nullptr);
    REQUIRE(std::string(create_err).find("CreateCdmInstance") != std::string::npos);
    scenario.set_value(nullptr);
}

TEST_CASE("Host probes exercise the provider ABI boundary", "[integration]") {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar home{"HOME", temp.c_str()};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    std::string output;
    REQUIRE(run_probe(SLIMVINE_WV_PROBE_PATH, SLIMVINE_WV_V8_PROVIDER_PATH, &output) == 0);
    REQUIRE(output.find("provider=slimvine-wv") != std::string::npos);
    REQUIRE(output.find("level=L1") != std::string::npos);
    REQUIRE(output.find("drm=WIDEVINE_MODULAR") != std::string::npos);
    REQUIRE(output.find("svp=30") != std::string::npos);

    output.clear();
    REQUIRE(run_probe(SLIMVINE_PR_PROBE_PATH, SLIMVINE_PR_PROVIDER_PATH, &output) == 0);
    REQUIRE(output.find("provider=slimvine-pr") != std::string::npos);
    REQUIRE(output.find("drm=PLAYREADY") != std::string::npos);
    REQUIRE(output.find("svp=30") != std::string::npos);

    /* Each probe only accepts its own provider. */
    REQUIRE(run_probe(SLIMVINE_WV_PROBE_PATH, SLIMVINE_PR_PROVIDER_PATH) != 0);
    REQUIRE(run_probe(SLIMVINE_PR_PROBE_PATH, SLIMVINE_WV_V8_PROVIDER_PATH) != 0);
    REQUIRE(run_probe(SLIMVINE_WV_PROBE_PATH, "/no/such/provider.so") != 0);
}
