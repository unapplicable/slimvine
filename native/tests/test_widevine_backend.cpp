// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "cdm_runtime.h"
#include "provider_core.h"
#include "support/test_env.h"

#ifndef TEST_WV_INTERFACE
#define TEST_WV_INTERFACE 8
#endif

using namespace slimvine;
using namespace slimvine_test;

namespace slimvine {
void widevine_test_reset();
}

namespace {

struct Fixture {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    Fixture() { widevine_test_reset(); }
    ~Fixture() { widevine_test_reset(); }

    void set_scenario(const char *value) { scenario.set_value(value); }

    Runtime *open(char *err, size_t errn) {
        EventSink events;
        return Runtime::open(widevine_backend(), events, err, errn);
    }
};

struct RuntimeDeleter {
    void operator()(Runtime *r) const {
        if (r) r->close();
    }
};
using RuntimePtr = std::unique_ptr<Runtime, RuntimeDeleter>;

#if TEST_WV_INTERFACE != 0
RuntimePtr open_ok(Fixture &f) {
    char err[256] = "";
    Runtime *rt = f.open(err, sizeof(err));
    INFO("open error: " << err);
    REQUIRE(rt != nullptr);
    return RuntimePtr(rt);
}
#endif

} // namespace

TEST_CASE("Widevine backend metadata", "[widevine_backend]") {
    const ModuleBackend &b = widevine_backend();
    REQUIRE(std::string(b.key_system()) == "com.widevine.alpha");
    REQUIRE(std::string(b.drm_type()) == "WIDEVINE_MODULAR");
    REQUIRE(b.secure_video());
    REQUIRE_FALSE(b.allow_distinctive_identifier());
    REQUIRE_FALSE(b.allow_persistent_state());
#if TEST_WV_INTERFACE == 8
    REQUIRE(b.svp_version() == 30);
#elif TEST_WV_INTERFACE == 11
    REQUIRE(b.svp_version() == 40);
#endif

    const ProviderDescriptor &d = slimvine_provider_descriptor();
    REQUIRE(std::string(d.name) == "slimvine-wv");
    REQUIRE(std::string(d.uuid) == "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
    REQUIRE(std::string(d.key_system) == "com.widevine.alpha");
    REQUIRE(d.priority == 10);
    REQUIRE(d.backend().secure_video());
}

#if TEST_WV_INTERFACE == 0
TEST_CASE("Widevine rejects a v8 library with a mismatched function table", "[widevine_backend]") {
    Fixture f;
    char err[256] = "";
    REQUIRE(widevine_backend().available());
    Runtime *rt = f.open(err, sizeof(err));
    REQUIRE(rt == nullptr);
    REQUIRE(std::string(err).find("unknown Widevine v8 function table") != std::string::npos);
    REQUIRE_FALSE(widevine_backend().available());
}
#else

TEST_CASE("Widevine opens, licenses and decrypts through the chosen interface",
          "[widevine_backend]") {
    Fixture f;
    RuntimePtr rt = open_ok(f);

    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(std::string(sid) == "stub-session");
    REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) == 0);

    SampleDescriptor sample = {};
    sample.scheme = 1;
    const uint8_t key_id[] = {1, 2};
    const uint8_t iv[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint32_t subs[] = {1, 1};
    const uint8_t data[] = {0xaa, 0xbb};
    sample.key_id = key_id;
    sample.key_id_len = sizeof(key_id);
    sample.iv = iv;
    sample.iv_len = sizeof(iv);
    sample.subsamples = subs;
    sample.subsample_count = 1;
    sample.pts_us = 555;

    uint8_t *out = nullptr;
    uint32_t out_size = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out != nullptr);
    REQUIRE(out_size == sizeof(data));
    REQUIRE(memcmp(out, data, sizeof(data)) == 0);
    free(out);
}

TEST_CASE("Widevine adapter maps stream type / video flag", "[widevine_backend]") {
    Fixture f;
    f.set_scenario("decrypt_report_video");
    RuntimePtr rt = open_ok(f);
    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) == 0);
    SampleDescriptor sample = {};
    sample.scheme = 1;
    const uint8_t data[] = {1};
    uint8_t *out = nullptr;
    uint32_t out_size = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out_size == 1);
#if TEST_WV_INTERFACE == 8
    REQUIRE(out[0] == 1); /* legacy InputBuffer.is_video */
#else
    REQUIRE(out[0] == 1); /* StreamType::video */
#endif
    free(out);
    REQUIRE(rt->decrypt(0, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out_size == 1);
    REQUIRE(out[0] == 0);
    free(out);
}

TEST_CASE("Widevine handles create/init failures and reset", "[widevine_backend]") {
    Fixture f;
    char err[256] = "";

    f.set_scenario("create_fail");
    Runtime *rt = f.open(err, sizeof(err));
    REQUIRE(rt == nullptr);
    REQUIRE(std::string(err).find("CreateCdmInstance") != std::string::npos);
    REQUIRE_FALSE(widevine_backend().available());
    widevine_test_reset();
    f.set_scenario(nullptr);

#if TEST_WV_INTERFACE == 11
    f.set_scenario("init_false");
    rt = f.open(err, sizeof(err));
    REQUIRE(rt == nullptr);
    REQUIRE(std::string(err) == "Initialize failed");
    REQUIRE_FALSE(widevine_backend().available());
    widevine_test_reset();
    f.set_scenario(nullptr);

    /* CreateCdmInstance(v11) rejected, so the backend must fall back to v10. */
    f.set_scenario("reject_v11");
    RuntimePtr fallback = open_ok(f);
    char sid[128] = "";
    char e[128] = "";
    REQUIRE(fallback->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), e, sizeof(e)) == 0);
    REQUIRE(std::string(sid) == "stub-session");
#endif
}

#if TEST_WV_INTERFACE == 8
TEST_CASE("Widevine v8 adapter rejects cbcs before calling the module", "[widevine_backend]") {
    Fixture f;
    RuntimePtr rt = open_ok(f);
    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) == 0);
    SampleDescriptor sample = {};
    sample.scheme = 2;
    const uint8_t data[] = {1, 2};
    uint8_t *out = nullptr;
    uint32_t out_size = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) ==
            static_cast<int>(cdm::kDecryptError));
    REQUIRE(out == nullptr);
}
#endif
#endif
