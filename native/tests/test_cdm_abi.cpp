// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <stddef.h>
#include <stdint.h>

#include "cdm_abi.h"

using namespace slimvine;

TEST_CASE("CDM ABI enum values and fixed-size layouts", "[cdm_abi]") {
    REQUIRE(cdm::kSuccess == 0);
    REQUIRE(cdm::kNeedMoreData == 1);
    REQUIRE(cdm::kNoKey == 2);
    REQUIRE(cdm::kDecryptError == 4);
    REQUIRE(cdm::kDeferredInitialization == 6);

    REQUIRE(static_cast<uint32_t>(cdm::EncryptionScheme::kUnencrypted) == 0);
    REQUIRE(static_cast<uint32_t>(cdm::EncryptionScheme::kCenc) == 1);
    REQUIRE(static_cast<uint32_t>(cdm::EncryptionScheme::kCbcs) == 2);
    REQUIRE(static_cast<uint32_t>(cdm::Exception::kNotSupportedError) == 1);
    REQUIRE(cdm::kUsable == 0);
    REQUIRE(cdm::kReleased == 6);
    REQUIRE(cdm::kStreamTypeAudio == 0);
    REQUIRE(cdm::kStreamTypeVideo == 1);
    REQUIRE(cdm::kCenc == 0);
    REQUIRE(cdm::kKeyIds == 1);
    REQUIRE(cdm::kWebM == 2);

    REQUIRE(sizeof(cdm::SubsampleEntry) == 8);
    REQUIRE(sizeof(cdm::Pattern) == 8);
    REQUIRE(sizeof(cdm::Policy) == 4);

    if (sizeof(void *) == 8) {
        REQUIRE(sizeof(cdm::InputBufferV2) == 80);
        REQUIRE(offsetof(cdm::InputBufferV2, data) == 0);
        REQUIRE(offsetof(cdm::InputBufferV2, data_size) == 8);
        REQUIRE(offsetof(cdm::InputBufferV2, encryption_scheme) == 12);
        REQUIRE(offsetof(cdm::InputBufferV2, key_id) == 16);
        REQUIRE(offsetof(cdm::InputBufferV2, key_id_size) == 24);
        REQUIRE(offsetof(cdm::InputBufferV2, iv) == 32);
        REQUIRE(offsetof(cdm::InputBufferV2, iv_size) == 40);
        REQUIRE(offsetof(cdm::InputBufferV2, subsamples) == 48);
        REQUIRE(offsetof(cdm::InputBufferV2, num_subsamples) == 56);
        REQUIRE(offsetof(cdm::InputBufferV2, pattern) == 64);
        REQUIRE(offsetof(cdm::InputBufferV2, timestamp) == 72);
        REQUIRE(sizeof(cdm::InputBufferLegacy) == 88);
        REQUIRE(offsetof(cdm::InputBufferLegacy, key_id) == 16);
        REQUIRE(offsetof(cdm::InputBufferLegacy, timestamp) == 64);
        REQUIRE(offsetof(cdm::InputBufferLegacy, is_video) == 80);
    } else {
        REQUIRE(sizeof(cdm::InputBufferV2) == 64);
        REQUIRE(offsetof(cdm::InputBufferV2, key_id) == 12);
        REQUIRE(offsetof(cdm::InputBufferV2, timestamp) == 56);
        REQUIRE(offsetof(cdm::InputBufferLegacy, key_id) == 12);
        REQUIRE(offsetof(cdm::InputBufferLegacy, timestamp) == 40);
        REQUIRE(offsetof(cdm::InputBufferLegacy, is_video) == 56);
    }
}
