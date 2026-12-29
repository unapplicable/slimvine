// SPDX-License-Identifier: GPL-3.0-or-later
// slimvine provider for WebOS-ATL's atl_drm_provider.h ABI.
// Wraps the webOS 4 Widevine CDM host (cdm.cpp) with sessions keyed by Android's MediaDrm session id.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "atl_drm_provider.h"
#include "cdm.h"

namespace {

struct Instance {
    tvf_cdm *cdm = nullptr;
    std::string key_system;
    std::mutex sessions_mu;
    std::map<std::string, std::string> sessions; /* Android sid bytes -> CDM sid */
    std::map<std::string, int> request_types;    /* Android sid bytes -> ATL_DRM_REQUEST_* */
    std::mutex msg_mu;
    std::vector<uint8_t> message;
    std::string message_sid;
    int message_type = -1;
    std::mutex event_mu;
    atl_drm_event_fn event_fn = nullptr;
    void *event_user = nullptr;
    std::atomic<bool> has_usable{false};
};

void set_err(char *err, size_t errn, const char *msg) {
    if (err && errn) snprintf(err, errn, "%s", msg ? msg : "");
}

void on_message(void *u, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    Instance *in = (Instance *) u;
    std::string cdm_sid = sid ? sid : "";
    {
        std::lock_guard<std::mutex> l(in->msg_mu);
        in->message.assign(msg, msg + len);
        in->message_sid = cdm_sid;
        in->message_type = type;
    }
    fprintf(stderr, "SLIMVINE: cdm message sid=%s type=%d len=%u\n", cdm_sid.c_str(), type, len);
    if (type != 1) return; /* type 1 = license renewal request */
    /* The CDM's session id is internal; find the Android MediaDrm session that owns it. */
    std::string android_sid;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        for (const auto &kv : in->sessions) {
            if (kv.second == cdm_sid) {
                android_sid = kv.first;
                break;
            }
        }
    }
    if (android_sid.empty()) return;
    atl_drm_event_fn fn = nullptr;
    void *user = nullptr;
    {
        std::lock_guard<std::mutex> l(in->event_mu);
        fn = in->event_fn;
        user = in->event_user;
    }
    if (fn) {
        fprintf(stderr, "SLIMVINE: signaling key renewal for cdm=%s android=%zu bytes\n", cdm_sid.c_str(),
                android_sid.size());
        fn(user, ATL_DRM_EVENT_KEY_REQUIRED, (const uint8_t *) android_sid.data(), android_sid.size());
    }
}

void on_keys(void *u, const char *sid, const cdm_key *keys, int n) {
    Instance *in = (Instance *) u;
    bool usable = false;
    std::string log;
    for (int i = 0; i < n; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++)
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        if (keys[i].status == CDM_KEY_USABLE) usable = true;
        if (log.size() < 600) {
            if (!log.empty()) log += ",";
            log += id;
            log += "=";
            log += std::to_string(keys[i].status);
        }
    }
    in->has_usable.store(usable);
    fprintf(stderr, "SLIMVINE: cdm keys sid=%s n=%d usable=%d [%s]\n", sid ? sid : "", n, usable ? 1 : 0, log.c_str());
}

void on_closed(void *u, const char *sid) {
    (void) u;
    fprintf(stderr, "SLIMVINE: cdm session closed %s\n", sid ? sid : "");
}

std::string sid_key(const uint8_t *sid, size_t n) {
    return std::string((const char *) sid, (const char *) sid + n);
}

/* ---- provider ABI ---- */

int probe_fn(const char *uuid, atl_drm_caps *caps) {
    if (!uuid || !caps) return ATL_DRM_ERR_UNSUPPORTED;
    const char *ks = cdm_key_system_for_uuid(uuid);
    if (!ks || !cdm_supported(ks)) return ATL_DRM_ERR_UNSUPPORTED;
    memset(caps, 0, sizeof(*caps));
    caps->struct_size = sizeof(*caps);
    caps->abi_version = ATL_DRM_ABI_VERSION;
    snprintf(caps->provider, sizeof(caps->provider), "slimvine");
    snprintf(caps->uuid, sizeof(caps->uuid), "%s", uuid);
    caps->max_security_level = 5; /* MediaDrm.SECURITY_LEVEL_HW_SECURE_ALL */
    snprintf(caps->security_level, sizeof(caps->security_level), "L1");
    bool pr = !strcmp(ks, "com.microsoft.playready") || !strcmp(ks, "com.microsoft.playready.recommendation");
    snprintf(caps->vendor, sizeof(caps->vendor), "%s", pr ? "Microsoft" : "Google");
    snprintf(caps->version, sizeof(caps->version), "%s", pr ? "1.0.0.0" : "14.0.0");
    snprintf(caps->description, sizeof(caps->description), "slimvine webOS %s (TV CDM)",
             pr ? "PlayReady" : "Widevine");
    snprintf(caps->algorithms, sizeof(caps->algorithms), "AESCTR");
    snprintf(caps->system_id, sizeof(caps->system_id), "%s", pr ? "9a04f07998404286ab92e65be0885f95"
                                                            : "edef8ba979d64acea3c827dcd51d21ed");
    memset(caps->device_unique_id, 0, sizeof(caps->device_unique_id));
    memcpy(caps->device_unique_id, "slimvine", 8);
    caps->device_unique_id_len = 32;
    const char *dt = cdm_drm_type(ks);
    snprintf(caps->drm_type, sizeof(caps->drm_type), "%s", dt ? dt : "");
    caps->svp_version = cdm_svp_version(ks);
    caps->flags = cdm_secure_video(ks) ? ATL_DRM_CAP_SECURE_PIPELINE : 0;
    caps->priority = pr ? 9 : 10;
    return 0;
}

void *create_fn(const char *uuid, char *err, size_t errn) {
    const char *ks = uuid ? cdm_key_system_for_uuid(uuid) : nullptr;
    if (!ks || !cdm_supported(ks)) {
        set_err(err, errn, "slimvine: unsupported UUID");
        return nullptr;
    }
    Instance *in = new Instance();
    in->key_system = ks;
    cdm_events ev = {on_message, on_keys, on_closed};
    in->cdm = cdm_open(ks, &ev, in, err, errn ? errn : 1);
    if (!in->cdm) {
        delete in;
        return nullptr;
    }
    fprintf(stderr, "SLIMVINE: provider active for %s, svpVersion=%d\n", ks, cdm_svp_version(ks));
    return in;
}

void destroy_fn(void *inst) {
    Instance *in = (Instance *) inst;
    if (!in) return;
    if (in->cdm) cdm_close(in->cdm);
    delete in;
}

int open_session_fn(void *inst, const uint8_t *sid, size_t sid_len, char *err, size_t errn) {
    Instance *in = (Instance *) inst;
    if (!in || !sid || sid_len == 0) {
        set_err(err, errn, "slimvine: invalid session id");
        return ATL_DRM_ERR_INVALID;
    }
    std::lock_guard<std::mutex> l(in->sessions_mu);
    in->sessions[sid_key(sid, sid_len)] = "";
    return 0;
}

void close_session_fn(void *inst, const uint8_t *sid, size_t sid_len) {
    Instance *in = (Instance *) inst;
    if (!in || !sid || sid_len == 0) return;
    std::string k = sid_key(sid, sid_len), cdm_sid;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        auto it = in->sessions.find(k);
        if (it == in->sessions.end()) return;
        cdm_sid = it->second;
        in->sessions.erase(it);
        in->request_types.erase(k);
    }
    if (!cdm_sid.empty() && in->cdm) {
        char e[256] = "";
        cdm_close_session(in->cdm, cdm_sid.c_str(), e, sizeof(e));
    }
}

int get_key_request_fn(void *inst, const uint8_t *sid, size_t sid_len, const uint8_t *init, size_t init_len,
                       const char *mime_type, int key_type, const char *const *optional_params,
                       char *err, size_t errn, uint8_t **out, size_t *out_len) {
    (void) optional_params;
    Instance *in = (Instance *) inst;
    if (out) *out = nullptr;
    if (out_len) *out_len = 0;
    if (!in || !in->cdm || !sid || sid_len == 0) {
        set_err(err, errn, "slimvine: invalid provider/session");
        return ATL_DRM_ERR_INVALID;
    }
    std::string k = sid_key(sid, sid_len);

    /* Existing session: the only expected request is the renewal the CDM announced with message type 1. */
    std::string existing_cdm;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        auto it = in->sessions.find(k);
        if (it != in->sessions.end()) existing_cdm = it->second;
    }
    if (!existing_cdm.empty()) {
        std::vector<uint8_t> msg;
        bool renewal = false;
        {
            std::lock_guard<std::mutex> l(in->msg_mu);
            if (in->message_type == 1 && in->message_sid == existing_cdm && !in->message.empty()) {
                msg = in->message;
                in->message.clear();
                in->message_type = -1;
                renewal = true;
            }
        }
        if (!renewal) {
            set_err(err, errn, "slimvine: no pending renewal for session");
            return ATL_DRM_ERR_INVALID;
        }
        {
            std::lock_guard<std::mutex> l(in->sessions_mu);
            in->request_types[k] = ATL_DRM_REQUEST_RENEWAL;
        }
        uint8_t *p = (uint8_t *) malloc(msg.size());
        if (!p) {
            set_err(err, errn, "out of memory");
            return ATL_DRM_ERR_INTERNAL;
        }
        memcpy(p, msg.data(), msg.size());
        if (out) *out = p;
        if (out_len) *out_len = msg.size();
        fprintf(stderr, "SLIMVINE: renewal key request cdm=%s request=%zu bytes\n", existing_cdm.c_str(), msg.size());
        return 0;
    }

    {
        std::lock_guard<std::mutex> l(in->msg_mu);
        in->message.clear();
        in->message_type = -1;
    }
    char cdm_sid[256] = "";
    char e[256] = "";
    const char *init_type = (mime_type && (strstr(mime_type, "webm") || strstr(mime_type, "WebM"))) ? "webm" : "cenc";
    if (getenv("SLIMVINE_DEBUG_DECRYPT")) {
        fprintf(stderr, "SLIMVINE: get_key_request mime=%s init=%zu key_type=%d type=%s first=", mime_type ? mime_type : "-",
                init_len, key_type, init_type);
        for (size_t i = 0; i < init_len && i < 16; i++) fprintf(stderr, "%02x", init[i]);
        fprintf(stderr, "\n");
    }
    int persistent = key_type == 2 ? 1 : 0; /* KEY_TYPE_OFFLINE */
    if (cdm_create_session(in->cdm, persistent, init_type, init_len ? init : nullptr, (uint32_t) init_len,
                           cdm_sid, sizeof(cdm_sid), e, sizeof(e)) != 0) {
        set_err(err, errn, e[0] ? e : "cdm_create_session failed");
        fprintf(stderr, "SLIMVINE: create_session failed: %s\n", e[0] ? e : "?");
        return ATL_DRM_ERR_INTERNAL;
    }
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        in->sessions[k] = cdm_sid;
        in->request_types[k] = ATL_DRM_REQUEST_INITIAL;
    }
    fprintf(stderr, "SLIMVINE: CDM session %s\n", cdm_sid);
    std::vector<uint8_t> msg;
    {
        std::lock_guard<std::mutex> l(in->msg_mu);
        msg = in->message;
    }
    if (msg.empty()) {
        set_err(err, errn, "CDM produced no key request");
        return ATL_DRM_ERR_INTERNAL;
    }
    uint8_t *p = (uint8_t *) malloc(msg.size());
    if (!p) {
        set_err(err, errn, "out of memory");
        return ATL_DRM_ERR_INTERNAL;
    }
    memcpy(p, msg.data(), msg.size());
    if (out) *out = p;
    if (out_len) *out_len = msg.size();
    fprintf(stderr, "SLIMVINE: startSession cdm=%s request=%zu bytes\n", cdm_sid, msg.size());
    return 0;
}

int provide_key_response_fn(void *inst, const uint8_t *sid, size_t sid_len, const uint8_t *response,
                            size_t response_len, char *err, size_t errn, uint8_t **out, size_t *out_len) {
    Instance *in = (Instance *) inst;
    if (out) *out = nullptr;
    if (out_len) *out_len = 0;
    if (!in || !in->cdm || !sid || sid_len == 0) {
        set_err(err, errn, "slimvine: invalid provider/session");
        return ATL_DRM_ERR_INVALID;
    }
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        auto it = in->sessions.find(sid_key(sid, sid_len));
        if (it == in->sessions.end() || it->second.empty()) {
            set_err(err, errn, "slimvine: unknown session");
            return ATL_DRM_ERR_INVALID;
        }
        cdm_sid = it->second;
    }
    char e[256] = "";
    if (cdm_update_session(in->cdm, cdm_sid.c_str(), response, (uint32_t) response_len, e, sizeof(e)) != 0) {
        set_err(err, errn, e[0] ? e : "cdm_update_session failed");
        fprintf(stderr, "SLIMVINE: update_session failed: %s\n", e[0] ? e : "?");
        return ATL_DRM_ERR_INTERNAL;
    }
    fprintf(stderr, "SLIMVINE: license accepted for %s, usable=%d\n", cdm_sid.c_str(), in->has_usable.load() ? 1 : 0);
    return 0;
}

void set_event_callback_fn(void *inst, atl_drm_event_fn fn, void *user) {
    Instance *in = (Instance *) inst;
    if (!in) return;
    std::lock_guard<std::mutex> l(in->event_mu);
    in->event_fn = fn;
    in->event_user = user;
}

int last_key_request_type_fn(void *inst, const uint8_t *sid, size_t sid_len) {
    Instance *in = (Instance *) inst;
    if (!in || !sid || sid_len == 0) return ATL_DRM_REQUEST_INITIAL;
    std::lock_guard<std::mutex> l(in->sessions_mu);
    auto it = in->request_types.find(sid_key(sid, sid_len));
    return it == in->request_types.end() ? ATL_DRM_REQUEST_INITIAL : it->second;
}

int query_key_status_fn(void *inst, const uint8_t *sid, size_t sid_len, char *out, size_t out_n,
                        char *err, size_t errn) {
    (void) inst; (void) sid; (void) sid_len; (void) err; (void) errn;
    if (!out || out_n == 0) return ATL_DRM_ERR_INVALID;
    snprintf(out, out_n, "LicenseDurationRemaining=2147483647;PlaybackDurationRemaining=2147483647");
    return 0;
}

int remove_keys_fn(void *inst, const uint8_t *sid, size_t sid_len) {
    Instance *in = (Instance *) inst;
    if (!in || !sid || sid_len == 0) return ATL_DRM_ERR_INVALID;
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        auto it = in->sessions.find(sid_key(sid, sid_len));
        if (it != in->sessions.end()) cdm_sid = it->second;
    }
    if (!cdm_sid.empty() && in->cdm) {
        char e[256] = "";
        cdm_remove_session(in->cdm, cdm_sid.c_str(), e, sizeof(e));
    }
    return 0;
}

int decrypt_fn(void *inst, const atl_drm_sample *sample, atl_drm_decrypt_result *result,
               char *err, size_t errn) {
    Instance *in = (Instance *) inst;
    if (!in || !in->cdm || !sample || !result) {
        set_err(err, errn, "slimvine: invalid decrypt arguments");
        return ATL_DRM_ERR_INVALID;
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    result->abi_version = ATL_DRM_ABI_VERSION;
    if (sample->mode == 2) {
        set_err(err, errn, "cbcs/AES-CBC not supported by webOS 4 Widevine v8");
        return ATL_DRM_ERR_UNSUPPORTED;
    }
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> l(in->sessions_mu);
        auto it = in->sessions.find(sid_key(sample->sid, sample->sid_len));
        if (it == in->sessions.end() || it->second.empty()) {
            set_err(err, errn, "slimvine: unknown session");
            return ATL_DRM_ERR_INVALID;
        }
        cdm_sid = it->second;
    }
    (void) cdm_sid; /* cdm_decrypt uses the CDM's active session internally */
    uint8_t iv16[16] = {0};
    if (sample->iv && sample->iv_len) {
        size_t n = sample->iv_len < 16 ? sample->iv_len : 16;
        memcpy(iv16, sample->iv, n);
    }
    std::vector<uint32_t> subs;
    cdm_sample s = {};
    // tvfrontend's webmedia feeds the webOS 4 CDM v8 secure path timestamp 0: InputBuffer.timestamp is not
    // used for the SVP records from Decrypt().
    s.pts_us = 0;
    s.crypt = sample->crypt_blocks;
    s.skip = sample->skip_blocks;
    if (sample->mode == ATL_DRM_CRYPTO_UNENCRYPTED || sample->data_len == 0) {
        subs.resize(2);
        subs[0] = (uint32_t) sample->data_len;
        subs[1] = 0;
        s.scheme = 1;
        s.iv = iv16;
        s.iv_len = 16;
        s.subs = subs.data();
        s.nsubs = 1;
        s.kid = nullptr;
        s.kid_len = 0;
    } else {
        if (sample->num_subsamples <= 0 || sample->num_subsamples > 4096 ||
            !sample->clear_bytes || !sample->enc_bytes) {
            set_err(err, errn, "slimvine: invalid subsample info");
            return ATL_DRM_ERR_INVALID;
        }
        uint64_t covered = 0;
        subs.resize((size_t) sample->num_subsamples * 2);
        for (int i = 0; i < sample->num_subsamples; i++) {
            if (sample->clear_bytes[i] < 0 || sample->enc_bytes[i] < 0) {
                set_err(err, errn, "slimvine: negative subsample length");
                return ATL_DRM_ERR_INVALID;
            }
            subs[i * 2] = (uint32_t) sample->clear_bytes[i];
            subs[i * 2 + 1] = (uint32_t) sample->enc_bytes[i];
            covered += (uint64_t) sample->clear_bytes[i] + (uint64_t) sample->enc_bytes[i];
        }
        if (covered != sample->data_len) {
            char e[128];
            snprintf(e, sizeof(e), "subsamples cover %llu bytes, sample is %zu",
                     (unsigned long long) covered, sample->data_len);
            set_err(err, errn, e);
            return ATL_DRM_ERR_INVALID;
        }
        s.scheme = 1; /* cenc */
        s.iv = iv16;
        s.iv_len = 16;
        s.subs = subs.data();
        s.nsubs = (uint32_t) sample->num_subsamples;
        s.kid = sample->key;
        s.kid_len = (uint32_t) sample->key_len;
    }
    static std::atomic<unsigned long> vid_calls{0}, aud_calls{0};
    unsigned long call_no = sample->video ? ++vid_calls : ++aud_calls;
    uint8_t *out = nullptr;
    uint32_t outn = 0;
    int rc = cdm_decrypt(in->cdm, sample->video ? 1 : 0, &s, sample->data,
                         (uint32_t) sample->data_len, &out, &outn);
    if (getenv("SLIMVINE_DEBUG_DECRYPT") &&
        ((sample->video && (call_no <= 3 || call_no % 250 == 0)) || (!sample->video && (call_no <= 3 || call_no % 500 == 0))))
        fprintf(stderr, "SLIMVINE: decrypt#%lu video=%d rc=%d mode=%d in=%zu out=%u pts=%lld\n",
                call_no, sample->video ? 1 : 0, rc, (int) sample->mode, sample->data_len, outn, (long long) sample->pts_us);
    if (rc != 0) {
        char e[128];
        snprintf(e, sizeof(e), "cdm decrypt failed rc=%d (mode=%d video=%d size=%zu)",
                 rc, (int) sample->mode, sample->video ? 1 : 0, sample->data_len);
        set_err(err, errn, e);
        fprintf(stderr, "SLIMVINE: %s\n", e);
        return ATL_DRM_ERR_DECRYPT;
    }
    result->data = out;
    result->data_len = outn;
    result->output_mode = sample->video && cdm_secure_video(in->key_system.c_str()) ? ATL_DRM_OUTPUT_SECURE_PIPELINE
                                                                                  : ATL_DRM_OUTPUT_CLEAR;
    const char *dt = cdm_drm_type(in->key_system.c_str());
    snprintf(result->drm_type, sizeof(result->drm_type), "%s", dt ? dt : "");
    result->svp_version = cdm_svp_version(in->key_system.c_str());
    return 0;
}

void free_bytes_fn(void *inst, void *ptr) {
    (void) inst;
    free(ptr);
}

void set_log_fn(void *inst, atl_drm_log_fn fn, void *user) {
    (void) inst; (void) fn; (void) user;
}

const atl_drm_provider provider = {
    sizeof(provider),
    ATL_DRM_ABI_VERSION,
    "slimvine",
    probe_fn,
    create_fn,
    destroy_fn,
    open_session_fn,
    close_session_fn,
    get_key_request_fn,
    provide_key_response_fn,
    query_key_status_fn,
    remove_keys_fn,
    decrypt_fn,
    free_bytes_fn,
    set_log_fn,
    set_event_callback_fn,
    last_key_request_type_fn,
};

} // namespace

extern "C" const atl_drm_provider *atl_drm_provider_get(uint32_t abi_version) {
    return abi_version == ATL_DRM_ABI_VERSION ? &provider : nullptr;
}
