# SPDX-License-Identifier: GPL-3.0-or-later
# Cross build for the armel (softfp, glibc <= 2.24) webOS artifacts and
# host-native tests (Catch2, no platform libraries).

CROSS_COMPILE ?= arm-linux-gnueabi-
CC := $(CROSS_COMPILE)gcc
CXX := $(CROSS_COMPILE)g++
STRIP := $(CROSS_COMPILE)strip
OBJDUMP := $(CROSS_COMPILE)objdump
OUT ?= ../work/native
OBJ := $(OUT)/obj

HOST_CC ?= cc
HOST_CXX ?= c++
HOST_CFLAGS ?= -O1 -g -Wall -Wextra -fPIC -pthread
HOST_CXXFLAGS ?= -std=gnu++14 -O1 -g -Wall -Wextra -fPIC -pthread

ARCH_FLAGS := -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb
CPPFLAGS_BUILD := -Iinclude -Icommon
SIZE_FLAGS := -ffunction-sections -fdata-sections -fvisibility=hidden
CFLAGS_BUILD := -O2 $(SIZE_FLAGS) -Wall -Wextra $(ARCH_FLAGS) -pthread $(CPPFLAGS_BUILD)
CXXFLAGS_BUILD := -std=gnu++14 -O2 $(SIZE_FLAGS) -Wall -Wextra -fPIC \
	$(ARCH_FLAGS) -fno-stack-protector -pthread $(CPPFLAGS_BUILD)
LDFLAGS_PLUGIN := -shared -Wl,--no-undefined -Wl,--gc-sections \
	-Wl,--exclude-libs,ALL -static-libstdc++ -static-libgcc $(ARCH_FLAGS)

COMMON_C := common/log.c
COMMON_CXX := common/cdm_library.cpp common/cdm_runtime.cpp common/provider_core.cpp
COMMON_OBJ := $(OBJ)/common/log.o $(OBJ)/common/cdm_library.o \
	$(OBJ)/common/cdm_runtime.o $(OBJ)/common/provider_core.o

WV_OBJ := $(OBJ)/widevine/widevine_backend.o
PR_OBJ := $(OBJ)/playready/playready_backend.o

WV_SO := $(OUT)/slimvine-wv.so
PR_SO := $(OUT)/slimvine-pr.so
WV_PROBE := $(OUT)/slimvine-wv-probe
PR_PROBE := $(OUT)/slimvine-pr-probe

JAVA_INC ?=
TESTS_DIR ?= ../tests

# Host-native test build (x86_64 or host arch; never links TV libraries).
HOST_OUT := $(OUT)/tests
HOST_OBJ := $(HOST_OUT)/obj
TEST_CPPFLAGS := -Iinclude -Icommon -Itests -Itests/third_party
CATCH_MAIN := $(HOST_OBJ)/catch_main.o
STUB_CDM := $(HOST_OUT)/stub-cdm.so
STUB_CDM_BAD := $(HOST_OUT)/stub-cdm-bad-v8.so
WV_V8_PROVIDER := $(HOST_OUT)/slimvine-wv-v8-test.so
WV_V11_PROVIDER := $(HOST_OUT)/slimvine-wv-v11-test.so
PR_PROVIDER := $(HOST_OUT)/slimvine-pr-test.so
HOST_WV_PROBE := $(HOST_OUT)/slimvine-wv-probe
HOST_PR_PROBE := $(HOST_OUT)/slimvine-pr-probe
HOST_COMMON_OBJ := $(HOST_OBJ)/log.o $(HOST_OBJ)/cdm_library.o \
	$(HOST_OBJ)/cdm_runtime.o
HOST_PROVIDER_COMMON_OBJ := $(HOST_COMMON_OBJ) $(HOST_OBJ)/provider_core.o
HOST_TESTS := $(HOST_OUT)/test_cdm_abi $(HOST_OUT)/test_cdm_library \
	$(HOST_OUT)/test_cdm_runtime $(HOST_OUT)/test_provider_core \
	$(HOST_OUT)/test_widevine_v8 $(HOST_OUT)/test_widevine_v11 \
	$(HOST_OUT)/test_widevine_bad_v8 $(HOST_OUT)/test_playready \
	$(HOST_OUT)/test_provider_integration

.PHONY: all everything plugins probes bundles verify test host-tests clean \
	atlvdec wvtest legacy-jni

all: plugins probes bundles verify

everything: all test

plugins: $(WV_SO) $(PR_SO)

probes: $(WV_PROBE) $(PR_PROBE)

bundles: plugins probes
	@mkdir -p $(OUT)/slimvine-wv $(OUT)/slimvine-pr
	@cp release/slimvine-wv/manifest.json $(OUT)/slimvine-wv/
	@cp $(WV_SO) $(WV_PROBE) $(OUT)/slimvine-wv/
	@cp release/slimvine-pr/manifest.json $(OUT)/slimvine-pr/
	@cp $(PR_SO) $(PR_PROBE) $(OUT)/slimvine-pr/

$(OBJ)/common/%.o: common/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS_BUILD) -c $< -o $@

$(OBJ)/common/%.o: common/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_BUILD) -c $< -o $@

$(OBJ)/widevine/%.o: widevine/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS_BUILD) -c $< -o $@

$(OBJ)/playready/%.o: playready/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS_BUILD) -c $< -o $@

$(WV_SO): $(COMMON_OBJ) $(WV_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(LDFLAGS_PLUGIN) -o $@ $^ -ldl -pthread
	$(STRIP) $@

$(PR_SO): $(COMMON_OBJ) $(PR_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(LDFLAGS_PLUGIN) -o $@ $^ -ldl -pthread
	$(STRIP) $@

$(WV_PROBE): common/probe.c include/atl_drm_provider.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_BUILD) -DSLIMVINE_PROBE_NAME='"slimvine-wv"' \
		-DSLIMVINE_PROBE_UUID='"edef8ba9-79d6-4ace-a3c8-27dcd51d21ed"' \
		-o $@ $< -ldl -static-libgcc
	$(STRIP) $@

$(PR_PROBE): common/probe.c include/atl_drm_provider.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_BUILD) -DSLIMVINE_PROBE_NAME='"slimvine-pr"' \
		-DSLIMVINE_PROBE_UUID='"9a04f079-9840-4286-ab92-e65be0885f95"' \
		-o $@ $< -ldl -static-libgcc
	$(STRIP) $@

verify: plugins probes
	@sh scripts/verify-artifacts.sh $(OUT)

# ---- Host-native tests -----------------------------------------------------

$(HOST_OBJ)/%.o: common/%.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -c $< -o $@

$(HOST_OBJ)/%.o: common/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(TEST_CPPFLAGS) -c $< -o $@

$(CATCH_MAIN): tests/catch_main.cpp tests/third_party/catch2/catch.hpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -c $< -o $@

$(STUB_CDM): tests/stubs/stub_cdm.cpp common/cdm_abi.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -shared -o $@ $< -pthread

$(STUB_CDM_BAD): tests/stubs/stub_cdm.cpp common/cdm_abi.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSTUB_BAD_V8_TABLE -shared -o $@ $< -pthread

$(HOST_WV_PROBE): common/probe.c include/atl_drm_provider.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -Iinclude -DSLIMVINE_PROBE_NAME='"slimvine-wv"' \
		-DSLIMVINE_PROBE_UUID='"edef8ba9-79d6-4ace-a3c8-27dcd51d21ed"' \
		-o $@ $< -ldl

$(HOST_PR_PROBE): common/probe.c include/atl_drm_provider.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -Iinclude -DSLIMVINE_PROBE_NAME='"slimvine-pr"' \
		-DSLIMVINE_PROBE_UUID='"9a04f079-9840-4286-ab92-e65be0885f95"' \
		-o $@ $< -ldl

$(HOST_OUT)/test_cdm_abi: $(CATCH_MAIN) tests/test_cdm_abi.cpp common/cdm_abi.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) \
		-o $@ $(CATCH_MAIN) tests/test_cdm_abi.cpp

$(HOST_OUT)/test_cdm_library: $(CATCH_MAIN) $(STUB_CDM) $(HOST_OBJ)/cdm_library.o \
		$(HOST_OBJ)/log.o tests/test_cdm_library.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) \
		-DSLIMVINE_STUB_CDM_PATH='"$(abspath $(STUB_CDM))"' \
		-o $@ $(CATCH_MAIN) tests/test_cdm_library.cpp \
		$(HOST_OBJ)/cdm_library.o $(HOST_OBJ)/log.o -ldl

$(HOST_OUT)/test_cdm_runtime: $(CATCH_MAIN) $(HOST_OBJ)/cdm_runtime.o $(HOST_OBJ)/log.o \
		tests/test_cdm_runtime.cpp tests/support/fake_module.h tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) \
		-o $@ $(CATCH_MAIN) tests/test_cdm_runtime.cpp \
		$(HOST_OBJ)/cdm_runtime.o $(HOST_OBJ)/log.o -ldl

$(HOST_OUT)/test_provider_core: $(CATCH_MAIN) $(HOST_OBJ)/provider_core.o \
		$(HOST_OBJ)/cdm_runtime.o $(HOST_OBJ)/log.o tests/test_provider_core.cpp \
		tests/support/fake_module.h tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) \
		-o $@ $(CATCH_MAIN) tests/test_provider_core.cpp \
		$(HOST_OBJ)/provider_core.o $(HOST_OBJ)/cdm_runtime.o $(HOST_OBJ)/log.o -ldl

$(HOST_OUT)/test_widevine_v8: $(CATCH_MAIN) $(STUB_CDM) $(HOST_COMMON_OBJ) \
		tests/test_widevine_backend.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DTEST_WV_INTERFACE=8 \
		-DSLIMVINE_WV_WRAPPER_LIBRARY='"/nonexistent/libwidevine-wrapper.so"' \
		-DSLIMVINE_WV_V8_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-o $@ $(CATCH_MAIN) tests/test_widevine_backend.cpp \
		$(HOST_COMMON_OBJ) widevine/widevine_backend.cpp -ldl -pthread

$(HOST_OUT)/test_widevine_v11: $(CATCH_MAIN) $(STUB_CDM) $(HOST_COMMON_OBJ) \
		tests/test_widevine_backend.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DTEST_WV_INTERFACE=11 \
		-DSLIMVINE_WV_WRAPPER_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-DSLIMVINE_WV_V8_LIBRARY='"/nonexistent/libwvcdm_shared.so"' \
		-o $@ $(CATCH_MAIN) tests/test_widevine_backend.cpp \
		$(HOST_COMMON_OBJ) widevine/widevine_backend.cpp -ldl -pthread

$(HOST_OUT)/test_widevine_bad_v8: $(CATCH_MAIN) $(STUB_CDM_BAD) $(HOST_COMMON_OBJ) \
		tests/test_widevine_backend.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DTEST_WV_INTERFACE=0 \
		-DSLIMVINE_WV_WRAPPER_LIBRARY='"/nonexistent/libwidevine-wrapper.so"' \
		-DSLIMVINE_WV_V8_LIBRARY='"$(abspath $(STUB_CDM_BAD))"' \
		-o $@ $(CATCH_MAIN) tests/test_widevine_backend.cpp \
		$(HOST_COMMON_OBJ) widevine/widevine_backend.cpp -ldl -pthread

$(HOST_OUT)/test_playready: $(CATCH_MAIN) $(STUB_CDM) $(HOST_COMMON_OBJ) \
		tests/test_playready_backend.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DSLIMVINE_PR_CDM_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-o $@ $(CATCH_MAIN) tests/test_playready_backend.cpp \
		$(HOST_COMMON_OBJ) playready/playready_backend.cpp -ldl -pthread

$(WV_V8_PROVIDER): $(STUB_CDM) $(HOST_PROVIDER_COMMON_OBJ) widevine/widevine_backend.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DSLIMVINE_WV_WRAPPER_LIBRARY='"/nonexistent/libwidevine-wrapper.so"' \
		-DSLIMVINE_WV_V8_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-shared -Wl,--no-undefined -o $@ $(HOST_PROVIDER_COMMON_OBJ) \
		widevine/widevine_backend.cpp -ldl -pthread

$(WV_V11_PROVIDER): $(STUB_CDM) $(HOST_PROVIDER_COMMON_OBJ) widevine/widevine_backend.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DSLIMVINE_WV_WRAPPER_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-DSLIMVINE_WV_V8_LIBRARY='"/nonexistent/libwvcdm_shared.so"' \
		-shared -Wl,--no-undefined -o $@ $(HOST_PROVIDER_COMMON_OBJ) \
		widevine/widevine_backend.cpp -ldl -pthread

$(PR_PROVIDER): $(STUB_CDM) $(HOST_PROVIDER_COMMON_OBJ) playready/playready_backend.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) -DSLIMVINE_TEST_HOOKS \
		-DSLIMVINE_PR_CDM_LIBRARY='"$(abspath $(STUB_CDM))"' \
		-shared -Wl,--no-undefined -o $@ $(HOST_PROVIDER_COMMON_OBJ) \
		playready/playready_backend.cpp -ldl -pthread

$(HOST_OUT)/test_provider_integration: $(CATCH_MAIN) $(WV_V8_PROVIDER) \
		$(WV_V11_PROVIDER) $(PR_PROVIDER) $(HOST_WV_PROBE) $(HOST_PR_PROBE) \
		tests/test_provider_integration.cpp tests/support/test_env.h
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_CPPFLAGS) \
		-DSLIMVINE_WV_V8_PROVIDER_PATH='"$(abspath $(WV_V8_PROVIDER))"' \
		-DSLIMVINE_WV_V11_PROVIDER_PATH='"$(abspath $(WV_V11_PROVIDER))"' \
		-DSLIMVINE_PR_PROVIDER_PATH='"$(abspath $(PR_PROVIDER))"' \
		-DSLIMVINE_WV_PROBE_PATH='"$(abspath $(HOST_WV_PROBE))"' \
		-DSLIMVINE_PR_PROBE_PATH='"$(abspath $(HOST_PR_PROBE))"' \
		-o $@ $(CATCH_MAIN) tests/test_provider_integration.cpp -ldl

host-tests: $(HOST_TESTS)

test: $(HOST_TESTS)
	@set -e; for t in $(HOST_TESTS); do \
		echo "== $$(basename $$t)"; \
		$$t; \
	done

# ---- Legacy and standalone targets ----------------------------------------

wvtest: $(OUT)/wvtest

$(OUT)/wvtest: $(OBJ)/common/log.o $(OBJ)/common/cdm_library.o \
		$(OBJ)/common/cdm_runtime.o $(WV_OBJ) $(TESTS_DIR)/wvtest.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++14 -O2 -Wall -Wextra $(ARCH_FLAGS) -pthread \
		$(CPPFLAGS_BUILD) -o $@ $(filter %.o,$^) $(TESTS_DIR)/wvtest.cpp \
		-ldl -pthread
	$(STRIP) $@

legacy-jni: $(OUT)/libslimvine-jni.so

$(OUT)/libslimvine-jni.so: $(OBJ)/common/log.o $(OBJ)/common/cdm_library.o \
		$(OBJ)/common/cdm_runtime.o $(WV_OBJ) legacy/slimvine_jni.cpp
	@mkdir -p $(dir $@)
	@test -n "$(JAVA_INC)" -a -f "$(JAVA_INC)/jni.h" || \
		{ echo "JAVA_INC with jni.h is required for legacy-jni" >&2; exit 1; }
	$(CXX) -std=gnu++14 -O2 -Wall -Wextra -fPIC $(ARCH_FLAGS) \
		-fno-stack-protector -pthread $(CPPFLAGS_BUILD) \
		-I$(JAVA_INC) -I$(JAVA_INC)/linux -shared -static-libstdc++ \
		-static-libgcc -o $@ $(filter %.o,$^) legacy/slimvine_jni.cpp -ldl -pthread
	$(STRIP) $@

atlvdec: $(OUT)/atlvdec

$(OUT)/atlvdec: atlvdec/atlvdec.c atlvdec/sf.c atlvdec/acb.c atlvdec/caps.c atlvdec/ssguard.c
	@mkdir -p $(dir $@)
	$(CC) -O2 -Wall -static-libgcc -rdynamic $(ARCH_FLAGS) -o $@ $^ -ldl -pthread
	$(STRIP) $@

clean:
	rm -rf $(OBJ) $(OUT)/slimvine-wv $(OUT)/slimvine-pr $(HOST_OUT)
