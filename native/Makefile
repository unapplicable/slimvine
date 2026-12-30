# SPDX-License-Identifier: GPL-3.0-or-later
# Cross build for the armel (softfp, glibc <= 2.24) webOS artifacts.

CROSS_COMPILE ?= arm-linux-gnueabi-
CC := $(CROSS_COMPILE)gcc
CXX := $(CROSS_COMPILE)g++
STRIP := $(CROSS_COMPILE)strip
OBJDUMP := $(CROSS_COMPILE)objdump
OUT ?= ../work/native
OBJ := $(OUT)/obj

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

.PHONY: all plugins probes bundles verify clean atlvdec wvtest legacy-jni

all: plugins probes bundles verify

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
	rm -rf $(OBJ) $(OUT)/slimvine-wv $(OUT)/slimvine-pr
