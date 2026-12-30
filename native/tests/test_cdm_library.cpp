// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch.hpp>

#include <string>

#include "cdm_library.h"

#ifndef SLIMVINE_STUB_CDM_PATH
#error "SLIMVINE_STUB_CDM_PATH must point to the host-native stub CDM"
#endif

using slimvine::LibrarySlot;

TEST_CASE("LibrarySlot loads a valid CDM library once", "[cdm_library]") {
    LibrarySlot slot(SLIMVINE_STUB_CDM_PATH, "InitializeCdmModule", 8);
    REQUIRE(slot.usable());

    std::string error;
    REQUIRE(slot.load(error));
    REQUIRE(error.empty());
    REQUIRE(slot.handle != nullptr);
    REQUIRE(slot.initialize != nullptr);
    REQUIRE(slot.create != nullptr);
    REQUIRE(slot.version != nullptr);
    REQUIRE(std::string(slot.version()) == "stub-1.0");

    /* A second load returns the cached handle without calling dlopen again. */
    REQUIRE(slot.load(error));
    REQUIRE(slot.handle != nullptr);
}

TEST_CASE("LibrarySlot supports the newer init symbol", "[cdm_library]") {
    LibrarySlot slot(SLIMVINE_STUB_CDM_PATH, "InitializeCdmModule_10", 11);
    REQUIRE(slot.usable());
    std::string error;
    REQUIRE(slot.load(error));
    REQUIRE(slot.max_interface == 11);
}

TEST_CASE("LibrarySlot fails cleanly for missing paths", "[cdm_library]") {
    LibrarySlot slot("/definitely/not/a/cdm/library.so", "InitializeCdmModule", 8);
    REQUIRE_FALSE(slot.usable());

    std::string error;
    REQUIRE_FALSE(slot.load(error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(slot.handle == nullptr);

    /* The slot remembers the failure for the process lifetime. */
    std::string second;
    REQUIRE_FALSE(slot.load(second));
    REQUIRE(second == "module not loadable");
}

TEST_CASE("LibrarySlot rejects a library with a missing init symbol", "[cdm_library]") {
    LibrarySlot slot(SLIMVINE_STUB_CDM_PATH, "MissingInitSymbol", 8);
    REQUIRE(slot.usable());

    std::string error;
    REQUIRE_FALSE(slot.load(error));
    REQUIRE(error == "entry points missing");
    REQUIRE(slot.handle == nullptr);

    std::string second;
    REQUIRE_FALSE(slot.load(second));
    REQUIRE(second == "module not loadable");
}

TEST_CASE("LibrarySlot fit state transitions", "[cdm_library]") {
    LibrarySlot failed(SLIMVINE_STUB_CDM_PATH, "InitializeCdmModule", 8);
    REQUIRE(failed.usable());
    failed.mark_failed();
    REQUIRE_FALSE(failed.usable());
    failed.mark_failed(); /* idempotent */
    REQUIRE_FALSE(failed.usable());

    LibrarySlot ready(SLIMVINE_STUB_CDM_PATH, "InitializeCdmModule", 8);
    ready.mark_ready();
    REQUIRE(ready.usable());
}
