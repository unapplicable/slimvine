// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "cdm_runtime.h"
#include "provider_core.h"
#include "support/test_env.h"

using namespace slimvine;
using namespace slimvine_test;

namespace slimvine {
void playready_test_reset();
}

namespace {

struct Fixture {
    TempDir temp;
    EnvVar storage{"ATL_DRM_STORAGE_DIR", temp.c_str()};
    EnvVar home{"HOME", temp.c_str()};
    EnvVar no_cdm{"SLIMVINE_CDM_DIR", nullptr};
    EnvVar scenario{"SLIMVINE_STUB_SCENARIO", nullptr};

    Fixture() { playready_test_reset(); }
    ~Fixture() { playready_test_reset(); }

    void set_scenario(const char *value) { scenario.set_value(value); }

    Runtime *open(char *err, size_t errn) {
        EventSink events;
        return Runtime::open(playready_backend(), events, err, errn);
    }
};

struct RuntimeDeleter {
    void operator()(Runtime *r) const {
        if (r) r->close();
    }
};
using RuntimePtr = std::unique_ptr<Runtime, RuntimeDeleter>;

RuntimePtr open_ok(Fixture &f) {
    char err[256] = "";
    Runtime *rt = f.open(err, sizeof(err));
    INFO("open error: " << err);
    REQUIRE(rt != nullptr);
    return RuntimePtr(rt);
}

} // namespace

TEST_CASE("PlayReady backend metadata", "[playready_backend]") {
    const ModuleBackend &b = playready_backend();
    REQUIRE(std::string(b.key_system()) == "com.microsoft.playready");
    REQUIRE(std::string(b.drm_type()) == "PLAYREADY");
    REQUIRE(b.svp_version() == 30);
    REQUIRE_FALSE(b.secure_video());
    REQUIRE(b.allow_distinctive_identifier());
    REQUIRE(b.allow_persistent_state());
    REQUIRE(b.available());

    const ProviderDescriptor &d = slimvine_provider_descriptor();
    REQUIRE(std::string(d.name) == "slimvine-pr");
    REQUIRE(std::string(d.uuid) == "9a04f079-9840-4286-ab92-e65be0885f95");
    REQUIRE(std::string(d.key_system) == "com.microsoft.playready");
    REQUIRE(d.priority == 9);
    REQUIRE_FALSE(d.backend().secure_video());
}

TEST_CASE("PlayReady opens, licenses and decrypts clear output", "[playready_backend]") {
    Fixture f;
    RuntimePtr rt = open_ok(f);
    char sid[256] = "";
    char err[256] = "";
    REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
    REQUIRE(std::string(sid) == "stub-session");
    REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) == 0);

    SampleDescriptor sample = {};
    sample.scheme = 1;
    const uint8_t data[] = {0x11, 0x22, 0x33};
    uint8_t *out = nullptr;
    uint32_t out_size = 0;
    REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out != nullptr);
    REQUIRE(out_size == sizeof(data));
    REQUIRE(memcmp(out, data, sizeof(data)) == 0);
    free(out);
}

TEST_CASE("PlayReady v7 adapter always requests clear samples", "[playready_backend]") {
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
    REQUIRE(out[0] == 0); /* is_video=0 even for video */
    free(out);
    REQUIRE(rt->decrypt(0, sample, data, sizeof(data), &out, &out_size) == 0);
    REQUIRE(out_size == 1);
    REQUIRE(out[0] == 0);
    free(out);
}

TEST_CASE("PlayReady handles create failures and v7 rejection", "[playready_backend]") {
    Fixture f;
    char err[256] = "";

    f.set_scenario("create_fail");
    Runtime *rt = f.open(err, sizeof(err));
    REQUIRE(rt == nullptr);
    REQUIRE(std::string(err).find("CreateCdmInstance") != std::string::npos);
    REQUIRE_FALSE(playready_backend().available());
    playready_test_reset();
    f.set_scenario(nullptr);

    /* v7 adapter rejects with the v7 Error enum overload. */
    f.set_scenario("reject_create");
    RuntimePtr rejected = open_ok(f);
    char sid[128] = "";
    char e[128] = "";
    REQUIRE(rejected->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), e, sizeof(e)) != 0);
    REQUIRE(std::string(e).find("error 11, code 77") != std::string::npos);
    f.set_scenario(nullptr);
}

TEST_CASE("PlayReady propagates update, load and decrypt statuses", "[playready_backend]") {
    SECTION("update failure") {
        Fixture f;
        f.set_scenario("update_fail");
        RuntimePtr rt = open_ok(f);
        char sid[256] = "";
        char err[256] = "";
        REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
        REQUIRE(rt->update_session(sid, nullptr, 0, err, sizeof(err)) != 0);
        REQUIRE(std::string(err).find("error 11, code 77") != std::string::npos);
    }
    SECTION("load failure") {
        Fixture f;
        f.set_scenario("load_fail");
        RuntimePtr rt = open_ok(f);
        char err[256] = "";
        REQUIRE(rt->load_session("missing", err, sizeof(err)) != 0);
        REQUIRE(std::string(err).find("error 11, code 77") != std::string::npos);
    }
    SECTION("decrypt failure") {
        Fixture f;
        f.set_scenario("decrypt_error");
        RuntimePtr rt = open_ok(f);
        char sid[256] = "";
        char err[256] = "";
        REQUIRE(rt->create_session(0, "cenc", nullptr, 0, sid, sizeof(sid), err, sizeof(err)) == 0);
        SampleDescriptor sample = {};
        sample.scheme = 1;
        const uint8_t data[] = {1};
        uint8_t *out = nullptr;
        uint32_t out_size = 0;
        REQUIRE(rt->decrypt(1, sample, data, sizeof(data), &out, &out_size) ==
                static_cast<int>(cdm::kDecryptError));
        REQUIRE(out == nullptr);
    }
}
