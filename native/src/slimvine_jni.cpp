// SPDX-License-Identifier: GPL-3.0-or-later
// JNI bridge between Android's MediaDrm/MediaCodec and the TV's WebOS Widevine v8 CDM.
#include <jni.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "cdm.h"

namespace {

struct DrmCtx {
    tvf_cdm *cdm = nullptr;
    std::vector<uint8_t> message;
    std::string message_sid;
    int message_type = -1;
    int keys_events = 0;
    bool has_usable = false;
    std::string last_error;
};

void on_message(void *u, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    DrmCtx *c = (DrmCtx *) u;
    c->message.assign(msg, msg + len);
    c->message_sid = sid ? sid : "";
    c->message_type = type;
    fprintf(stderr, "SLIMVINE: cdm message sid=%s type=%d len=%u\n", sid ? sid : "", type, len);
}

void on_keys(void *u, const char *sid, const cdm_key *keys, int n) {
    DrmCtx *c = (DrmCtx *) u;
    c->keys_events++;
    c->has_usable = false;
    std::string log;
    for (int i = 0; i < n; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++)
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        if (keys[i].status == CDM_KEY_USABLE) c->has_usable = true;
        if (log.size() < 600) {
            if (!log.empty()) log += ",";
            log += id;
            log += "=";
            log += std::to_string(keys[i].status);
        }
    }
    fprintf(stderr, "SLIMVINE: cdm keys sid=%s n=%d usable=%d [%s]\n", sid ? sid : "", n, c->has_usable ? 1 : 0,
            log.c_str());
}

void on_closed(void *u, const char *sid) {
    fprintf(stderr, "SLIMVINE: cdm session closed %s\n", sid ? sid : "");
}

std::string jstr(JNIEnv *env, jstring s) {
    if (!s) return "";
    const char *c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

jstring to_jstring(JNIEnv *env, const std::string &s) { return env->NewStringUTF(s.c_str()); }

std::vector<uint8_t> jbytes(JNIEnv *env, jbyteArray a) {
    std::vector<uint8_t> out;
    if (!a) return out;
    jsize n = env->GetArrayLength(a);
    if (n <= 0) return out;
    out.resize((size_t) n);
    env->GetByteArrayRegion(a, 0, n, (jbyte *) out.data());
    return out;
}

jbyteArray from_bytes(JNIEnv *env, const uint8_t *p, size_t n) {
    jbyteArray a = env->NewByteArray((jsize) n);
    if (a && n) env->SetByteArrayRegion(a, 0, (jsize) n, (const jbyte *) p);
    return a;
}

std::vector<jint> jints(JNIEnv *env, jintArray a) {
    std::vector<jint> out;
    if (!a) return out;
    jsize n = env->GetArrayLength(a);
    if (n <= 0) return out;
    out.resize((size_t) n);
    env->GetIntArrayRegion(a, 0, n, out.data());
    return out;
}

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_android_media_SlimvineDrm_nativeCreate(JNIEnv *, jclass) {
    mkdir("/tmp/slimvine-cdm", 0777);
    chmod("/tmp/slimvine-cdm", 0777);
    DrmCtx *ctx = new DrmCtx();
    cdm_events ev = {on_message, on_keys, on_closed};
    char err[256] = "";
    ctx->cdm = cdm_open("com.widevine.alpha", &ev, ctx, err, sizeof(err));
    if (!ctx->cdm) {
        fprintf(stderr, "SLIMVINE: cdm_open failed: %s\n", err);
        delete ctx;
        return 0;
    }
    fprintf(stderr, "SLIMVINE: Widevine CDM open, svpVersion=%d\n", cdm_svp_version("com.widevine.alpha"));
    return (jlong) (intptr_t) ctx;
}

JNIEXPORT void JNICALL Java_android_media_SlimvineDrm_nativeDestroy(JNIEnv *, jclass, jlong h) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx) return;
    if (ctx->cdm) cdm_close(ctx->cdm);
    delete ctx;
}

JNIEXPORT jstring JNICALL Java_android_media_SlimvineDrm_nativeStartSession(JNIEnv *env, jclass, jlong h,
                                                                           jbyteArray init, jint key_type) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx || !ctx->cdm) return nullptr;
    std::vector<uint8_t> data = jbytes(env, init);
    ctx->last_error.clear();
    ctx->message.clear();
    ctx->message_type = -1;
    char sid[256] = "";
    char err[256] = "";
    int persistent = key_type == 2 ? 1 : 0;
    if (cdm_create_session(ctx->cdm, persistent, "cenc", data.empty() ? nullptr : data.data(),
                           (uint32_t) data.size(), sid, sizeof(sid), err, sizeof(err)) != 0) {
        ctx->last_error = err[0] ? err : "cdm_create_session failed";
        fprintf(stderr, "SLIMVINE: create_session failed: %s\n", ctx->last_error.c_str());
        return nullptr;
    }
    fprintf(stderr, "SLIMVINE: CDM session %s\n", sid);
    return to_jstring(env, sid);
}

JNIEXPORT jbyteArray JNICALL Java_android_media_SlimvineDrm_nativeTakeMessage(JNIEnv *env, jclass, jlong h) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx || ctx->message.empty()) return nullptr;
    jbyteArray a = from_bytes(env, ctx->message.data(), ctx->message.size());
    ctx->message.clear();
    return a;
}

JNIEXPORT jint JNICALL Java_android_media_SlimvineDrm_nativeUpdateSession(JNIEnv *env, jclass, jlong h, jstring sid_j,
                                                                         jbyteArray response) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx || !ctx->cdm) return -1;
    std::string sid = jstr(env, sid_j);
    std::vector<uint8_t> data = jbytes(env, response);
    char err[256] = "";
    ctx->last_error.clear();
    if (cdm_update_session(ctx->cdm, sid.c_str(), data.data(), (uint32_t) data.size(), err, sizeof(err)) != 0) {
        ctx->last_error = err[0] ? err : "cdm_update_session failed";
        fprintf(stderr, "SLIMVINE: update_session failed: %s\n", ctx->last_error.c_str());
        return -1;
    }
    fprintf(stderr, "SLIMVINE: license accepted for %s, usable=%d\n", sid.c_str(), ctx->has_usable ? 1 : 0);
    return 0;
}

JNIEXPORT void JNICALL Java_android_media_SlimvineDrm_nativeCloseSession(JNIEnv *env, jclass, jlong h, jstring sid_j) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx || !ctx->cdm) return;
    std::string sid = jstr(env, sid_j);
    char err[256] = "";
    cdm_close_session(ctx->cdm, sid.c_str(), err, sizeof(err));
}

JNIEXPORT jstring JNICALL Java_android_media_SlimvineDrm_nativeLastError(JNIEnv *env, jclass, jlong h) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx) return to_jstring(env, "no CDM");
    return to_jstring(env, ctx->last_error);
}

JNIEXPORT jbyteArray JNICALL Java_android_media_SlimvineDrm_nativeDecrypt(
    JNIEnv *env, jclass, jlong h, jstring sid_j, jboolean video, jbyteArray key_j, jbyteArray iv_j,
    jintArray clear_j, jintArray enc_j, jint nsubs, jint crypt, jint skip, jint mode, jlong pts_us,
    jbyteArray data_j) {
    DrmCtx *ctx = (DrmCtx *) (intptr_t) h;
    if (!ctx || !ctx->cdm) return nullptr;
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
    if (!iv.empty()) memcpy(iv16, iv.data(), iv.size() < 16 ? iv.size() : 16);
    std::vector<uint32_t> subs;
    cdm_sample s = {};
    s.pts_us = pts_us;
    s.crypt = (uint32_t) crypt;
    s.skip = (uint32_t) skip;
    if (mode == 0 || data.empty()) {
        // Clear sample of an encrypted stream: cenc, zero IV, one fully clear subsample (what LG's browser does).
        subs.resize(2);
        subs[0] = (uint32_t) data.size();
        subs[1] = 0;
        s.scheme = 1;
        s.iv = iv16;
        s.iv_len = 16;
        s.subs = subs.data();
        s.nsubs = 1;
        s.kid = nullptr;
        s.kid_len = 0;
    } else {
        if (nsubs <= 0 || (size_t) nsubs > 4096 || clear.size() < (size_t) nsubs || enc.size() < (size_t) nsubs) {
            ctx->last_error = "invalid subsample info";
            return nullptr;
        }
        uint64_t covered = 0;
        subs.resize((size_t) nsubs * 2);
        for (int i = 0; i < nsubs; i++) {
            if (clear[i] < 0 || enc[i] < 0) {
                ctx->last_error = "negative subsample length";
                return nullptr;
            }
            subs[i * 2] = (uint32_t) clear[i];
            subs[i * 2 + 1] = (uint32_t) enc[i];
            covered += (uint64_t) clear[i] + (uint64_t) enc[i];
        }
        if (covered != data.size()) {
            char e[128];
            snprintf(e, sizeof(e), "subsamples cover %llu bytes, sample is %zu", (unsigned long long) covered,
                     data.size());
            ctx->last_error = e;
            return nullptr;
        }
        s.scheme = 1;  // cenc
        s.iv = iv16;
        s.iv_len = 16;
        s.subs = subs.data();
        s.nsubs = (uint32_t) nsubs;
        s.kid = key.empty() ? nullptr : key.data();
        s.kid_len = (uint32_t) key.size();
    }
    uint8_t *out = nullptr;
    uint32_t outn = 0;
    int rc = cdm_decrypt(ctx->cdm, video ? 1 : 0, &s, data.data(), (uint32_t) data.size(), &out, &outn);
    if (rc != 0) {
        char e[128];
        snprintf(e, sizeof(e), "cdm decrypt failed rc=%d (mode=%d video=%d size=%zu)", rc, (int) mode,
                 video ? 1 : 0, data.size());
        ctx->last_error = e;
        fprintf(stderr, "SLIMVINE: %s\n", e);
        return nullptr;
    }
    jbyteArray result = from_bytes(env, out, outn);
    free(out);
    return result;
}

}  // extern "C"
