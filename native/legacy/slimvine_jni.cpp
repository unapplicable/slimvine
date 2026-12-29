// SPDX-License-Identifier: GPL-3.0-or-later
// Legacy JNI bridge between Android MediaDrm/MediaCodec and the wheeled Widevine backend.
#include <jni.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "cdm_runtime.h"

namespace {

struct DrmCtx {
    slimvine::Runtime *cdm = nullptr;
    std::vector<uint8_t> message;
    std::string message_sid;
    int message_type = -1;
    int keys_events = 0;
    bool has_usable = false;
    std::string last_error;
};

void on_message(void *user, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    DrmCtx *ctx = static_cast<DrmCtx *>(user);
    if (msg && len) {
        ctx->message.assign(msg, msg + len);
    } else {
        ctx->message.clear();
    }
    ctx->message_sid = sid ? sid : "";
    ctx->message_type = type;
    fprintf(stderr, "SLIMVINE: cdm message sid=%s type=%d len=%u\n", sid ? sid : "", type, len);
}

void on_keys(void *user, const char *sid, const slimvine::KeyRecord *keys, int count) {
    DrmCtx *ctx = static_cast<DrmCtx *>(user);
    ctx->keys_events++;
    ctx->has_usable = false;
    std::string log;
    for (int i = 0; i < count; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++) {
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        }
        if (keys[i].state == slimvine::kKeyUsable) {
            ctx->has_usable = true;
        }
        if (log.size() < 600) {
            if (!log.empty()) {
                log += ",";
            }
            log += id;
            log += "=";
            log += std::to_string(keys[i].state);
        }
    }
    fprintf(stderr, "SLIMVINE: cdm keys sid=%s n=%d usable=%d [%s]\n", sid ? sid : "", count,
            ctx->has_usable ? 1 : 0, log.c_str());
}

void on_closed(void *, const char *sid) {
    fprintf(stderr, "SLIMVINE: cdm session closed %s\n", sid ? sid : "");
}

std::string jstr(JNIEnv *env, jstring value) {
    if (!value) {
        return "";
    }
    const char *chars = env->GetStringUTFChars(value, nullptr);
    std::string out = chars ? chars : "";
    if (chars) {
        env->ReleaseStringUTFChars(value, chars);
    }
    return out;
}

jstring to_jstring(JNIEnv *env, const std::string &value) {
    return env->NewStringUTF(value.c_str());
}

std::vector<uint8_t> jbytes(JNIEnv *env, jbyteArray array) {
    std::vector<uint8_t> out;
    if (!array) {
        return out;
    }
    jsize size = env->GetArrayLength(array);
    if (size <= 0) {
        return out;
    }
    out.resize(static_cast<size_t>(size));
    env->GetByteArrayRegion(array, 0, size, reinterpret_cast<jbyte *>(out.data()));
    return out;
}

jbyteArray from_bytes(JNIEnv *env, const uint8_t *data, size_t size) {
    jbyteArray array = env->NewByteArray(static_cast<jsize>(size));
    if (array && size) {
        env->SetByteArrayRegion(array, 0, static_cast<jsize>(size),
                                reinterpret_cast<const jbyte *>(data));
    }
    return array;
}

std::vector<jint> jints(JNIEnv *env, jintArray array) {
    std::vector<jint> out;
    if (!array) {
        return out;
    }
    jsize size = env->GetArrayLength(array);
    if (size <= 0) {
        return out;
    }
    out.resize(static_cast<size_t>(size));
    env->GetIntArrayRegion(array, 0, size, out.data());
    return out;
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_android_media_SlimvineDrm_nativeCreate(JNIEnv *, jclass) {
    const char *root = slimvine::default_storage_root();
    mkdir(root, 0777);
    chmod(root, 0777);
    DrmCtx *ctx = new DrmCtx();
    slimvine::EventSink events;
    events.user = ctx;
    events.message = on_message;
    events.keys = on_keys;
    events.closed = on_closed;
    char err[256] = "";
    ctx->cdm = slimvine::Runtime::open(slimvine::widevine_backend(), events, err, sizeof(err));
    if (!ctx->cdm) {
        fprintf(stderr, "SLIMVINE: cdm open failed: %s\n", err);
        delete ctx;
        return 0;
    }
    fprintf(stderr, "SLIMVINE: Widevine CDM open, svpVersion=%d\n", ctx->cdm->svp_version());
    return reinterpret_cast<jlong>(ctx);
}

JNIEXPORT void JNICALL Java_android_media_SlimvineDrm_nativeDestroy(JNIEnv *, jclass, jlong handle) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx) {
        return;
    }
    if (ctx->cdm) {
        ctx->cdm->close();
    }
    delete ctx;
}

JNIEXPORT jstring JNICALL Java_android_media_SlimvineDrm_nativeStartSession(
    JNIEnv *env, jclass, jlong handle, jbyteArray init, jint key_type) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx || !ctx->cdm) {
        return nullptr;
    }
    std::vector<uint8_t> data = jbytes(env, init);
    ctx->last_error.clear();
    ctx->message.clear();
    ctx->message_type = -1;
    char sid[256] = "";
    char err[256] = "";
    int persistent = key_type == 2 ? 1 : 0;
    if (ctx->cdm->create_session(persistent, "cenc", data.empty() ? nullptr : data.data(),
                                 static_cast<uint32_t>(data.size()), sid, sizeof(sid), err,
                                 sizeof(err)) != 0) {
        ctx->last_error = err[0] ? err : "create_session failed";
        fprintf(stderr, "SLIMVINE: create_session failed: %s\n", ctx->last_error.c_str());
        return nullptr;
    }
    fprintf(stderr, "SLIMVINE: CDM session %s\n", sid);
    return to_jstring(env, sid);
}

JNIEXPORT jbyteArray JNICALL Java_android_media_SlimvineDrm_nativeTakeMessage(
    JNIEnv *env, jclass, jlong handle) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx || ctx->message.empty()) {
        return nullptr;
    }
    jbyteArray array = from_bytes(env, ctx->message.data(), ctx->message.size());
    ctx->message.clear();
    return array;
}

JNIEXPORT jint JNICALL Java_android_media_SlimvineDrm_nativeUpdateSession(
    JNIEnv *env, jclass, jlong handle, jstring sid_j, jbyteArray response) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx || !ctx->cdm) {
        return -1;
    }
    std::string sid = jstr(env, sid_j);
    std::vector<uint8_t> data = jbytes(env, response);
    char err[256] = "";
    ctx->last_error.clear();
    if (ctx->cdm->update_session(sid.c_str(), data.data(), static_cast<uint32_t>(data.size()), err,
                                 sizeof(err)) != 0) {
        ctx->last_error = err[0] ? err : "update_session failed";
        fprintf(stderr, "SLIMVINE: update_session failed: %s\n", ctx->last_error.c_str());
        return -1;
    }
    fprintf(stderr, "SLIMVINE: license accepted for %s, usable=%d\n", sid.c_str(),
            ctx->has_usable ? 1 : 0);
    return 0;
}

JNIEXPORT void JNICALL Java_android_media_SlimvineDrm_nativeCloseSession(
    JNIEnv *env, jclass, jlong handle, jstring sid_j) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx || !ctx->cdm) {
        return;
    }
    std::string sid = jstr(env, sid_j);
    char ignored[256] = "";
    ctx->cdm->close_session(sid.c_str(), ignored, sizeof(ignored));
}

JNIEXPORT jstring JNICALL Java_android_media_SlimvineDrm_nativeLastError(
    JNIEnv *env, jclass, jlong handle) {
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx) {
        return to_jstring(env, "no CDM");
    }
    return to_jstring(env, ctx->last_error);
}

JNIEXPORT jbyteArray JNICALL Java_android_media_SlimvineDrm_nativeDecrypt(
    JNIEnv *env, jclass, jlong handle, jstring sid_j, jboolean video, jbyteArray key_j,
    jbyteArray iv_j, jintArray clear_j, jintArray enc_j, jint nsubs, jint crypt, jint skip,
    jint mode, jlong pts_us, jbyteArray data_j) {
    (void) sid_j;
    DrmCtx *ctx = reinterpret_cast<DrmCtx *>(handle);
    if (!ctx || !ctx->cdm) {
        return nullptr;
    }
    std::vector<uint8_t> data = jbytes(env, data_j);
    std::vector<uint8_t> key = jbytes(env, key_j);
    std::vector<uint8_t> iv = jbytes(env, iv_j);
    std::vector<jint> clear = jints(env, clear_j);
    std::vector<jint> enc = jints(env, enc_j);
    ctx->last_error.clear();

    if (mode == 2) {
        ctx->last_error = "cbcs/AES-CBC not supported by webOS 4 Widevine v8";
        return nullptr;
    }
    uint8_t iv16[16] = {0};
    if (!iv.empty()) {
        memcpy(iv16, iv.data(), iv.size() < 16 ? iv.size() : 16);
    }
    std::vector<uint32_t> subsamples;
    slimvine::SampleDescriptor sample = {};
    sample.scheme = 1;
    sample.iv = iv16;
    sample.iv_len = 16;
    sample.pts_us = pts_us;
    sample.crypt_blocks = static_cast<uint32_t>(crypt);
    sample.skip_blocks = static_cast<uint32_t>(skip);
    if (mode == 0 || data.empty()) {
        subsamples.resize(2);
        subsamples[0] = static_cast<uint32_t>(data.size());
        subsamples[1] = 0;
        sample.subsamples = subsamples.data();
        sample.subsample_count = 1;
        sample.key_id = nullptr;
        sample.key_id_len = 0;
    } else {
        if (nsubs <= 0 || static_cast<size_t>(nsubs) > 4096 ||
            clear.size() < static_cast<size_t>(nsubs) || enc.size() < static_cast<size_t>(nsubs)) {
            ctx->last_error = "invalid subsample info";
            return nullptr;
        }
        uint64_t covered = 0;
        subsamples.resize(static_cast<size_t>(nsubs) * 2);
        for (int i = 0; i < nsubs; i++) {
            if (clear[i] < 0 || enc[i] < 0) {
                ctx->last_error = "negative subsample length";
                return nullptr;
            }
            subsamples[i * 2] = static_cast<uint32_t>(clear[i]);
            subsamples[i * 2 + 1] = static_cast<uint32_t>(enc[i]);
            covered += static_cast<uint64_t>(clear[i]) + static_cast<uint64_t>(enc[i]);
        }
        if (covered != data.size()) {
            char message[128];
            snprintf(message, sizeof(message), "subsamples cover %llu bytes, sample is %zu",
                     static_cast<unsigned long long>(covered), data.size());
            ctx->last_error = message;
            return nullptr;
        }
        sample.subsamples = subsamples.data();
        sample.subsample_count = static_cast<uint32_t>(nsubs);
        sample.key_id = key.empty() ? nullptr : key.data();
        sample.key_id_len = static_cast<uint32_t>(key.size());
    }
    uint8_t *output = nullptr;
    uint32_t output_size = 0;
    int rc = ctx->cdm->decrypt(video ? 1 : 0, sample, data.data(),
                               static_cast<uint32_t>(data.size()), &output, &output_size);
    if (rc != 0) {
        char message[128];
        snprintf(message, sizeof(message), "cdm decrypt failed rc=%d (mode=%d video=%d size=%zu)",
                 rc, static_cast<int>(mode), video ? 1 : 0, data.size());
        ctx->last_error = message;
        fprintf(stderr, "SLIMVINE: %s\n", message);
        return nullptr;
    }
    jbyteArray result = from_bytes(env, output, output_size);
    free(output);
    return result;
}

} // extern "C"
