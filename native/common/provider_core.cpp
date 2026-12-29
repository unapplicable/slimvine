/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Common implementation of the atl_drm_provider C ABI. A provider shared
 * object links this file with one backend descriptor and one CDM backend.
 */
#include "provider_core.h"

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

namespace {

using slimvine::KeyRecord;
using slimvine::ModuleBackend;
using slimvine::ProviderDescriptor;
using slimvine::Runtime;
using slimvine::SampleDescriptor;

struct ProviderState {
    Runtime *cdm = nullptr;
    std::string key_system;

    std::mutex sessions_mu;
    std::map<std::string, std::string> sessions; /* Android sid -> CDM sid */
    std::map<std::string, int> request_types;    /* Android sid -> ATL_DRM_REQUEST_* */

    std::mutex message_mu;
    std::vector<uint8_t> message;
    std::string message_sid;
    int message_type = -1;

    std::mutex event_mu;
    atl_drm_event_fn event_fn = nullptr;
    void *event_user = nullptr;

    std::atomic<bool> has_usable{false};
};

void set_error(char *err, size_t errn, const char *message) {
    if (err && errn) {
        snprintf(err, errn, "%s", message ? message : "");
    }
}

std::string sid_key(const uint8_t *sid, size_t size) {
    return std::string(reinterpret_cast<const char *>(sid),
                       reinterpret_cast<const char *>(sid) + size);
}

void on_message(void *user, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    ProviderState *state = static_cast<ProviderState *>(user);
    std::string cdm_sid = sid ? sid : "";
    {
        std::lock_guard<std::mutex> lock(state->message_mu);
        if (msg && len) {
            state->message.assign(msg, msg + len);
        } else {
            state->message.clear();
        }
        state->message_sid = cdm_sid;
        state->message_type = type;
    }
    fprintf(stderr, "SLIMVINE: cdm message sid=%s type=%d len=%u\n", cdm_sid.c_str(), type, len);
    if (type != 1) {
        return; /* only renewal requests are forwarded through the provider ABI */
    }
    std::string android_sid;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        for (const auto &entry : state->sessions) {
            if (entry.second == cdm_sid) {
                android_sid = entry.first;
                break;
            }
        }
    }
    if (android_sid.empty()) {
        return;
    }
    atl_drm_event_fn callback = nullptr;
    void *callback_user = nullptr;
    {
        std::lock_guard<std::mutex> lock(state->event_mu);
        callback = state->event_fn;
        callback_user = state->event_user;
    }
    if (callback) {
        fprintf(stderr, "SLIMVINE: signaling key renewal for cdm=%s android=%zu bytes\n",
                cdm_sid.c_str(), android_sid.size());
        callback(callback_user, ATL_DRM_EVENT_KEY_REQUIRED,
                 reinterpret_cast<const uint8_t *>(android_sid.data()), android_sid.size());
    }
}

void on_keys(void *user, const char *sid, const KeyRecord *keys, int count) {
    ProviderState *state = static_cast<ProviderState *>(user);
    bool usable = false;
    std::string log;
    for (int i = 0; i < count; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++) {
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        }
        if (keys[i].state == slimvine::kKeyUsable) {
            usable = true;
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
    state->has_usable.store(usable);
    fprintf(stderr, "SLIMVINE: cdm keys sid=%s n=%d usable=%d [%s]\n", sid ? sid : "", count,
            usable ? 1 : 0, log.c_str());
}

void on_closed(void *, const char *sid) {
    fprintf(stderr, "SLIMVINE: cdm session closed %s\n", sid ? sid : "");
}

const ProviderDescriptor &descriptor() { return slimvine::slimvine_provider_descriptor(); }

bool uuid_matches(const char *requested) {
    return requested && strcasecmp(requested, descriptor().uuid) == 0;
}

int probe_provider(const char *uuid, atl_drm_caps *caps) {
    if (!uuid || !caps) {
        return ATL_DRM_ERR_UNSUPPORTED;
    }
    if (!uuid_matches(uuid)) {
        return ATL_DRM_ERR_UNSUPPORTED;
    }
    const ProviderDescriptor &desc = descriptor();
    const ModuleBackend &backend = desc.backend();
    if (!backend.available()) {
        return ATL_DRM_ERR_UNSUPPORTED;
    }
    memset(caps, 0, sizeof(*caps));
    caps->struct_size = sizeof(*caps);
    caps->abi_version = ATL_DRM_ABI_VERSION;
    snprintf(caps->provider, sizeof(caps->provider), "%s", desc.name);
    snprintf(caps->uuid, sizeof(caps->uuid), "%s", desc.uuid);
    caps->max_security_level = 5;
    snprintf(caps->security_level, sizeof(caps->security_level), "L1");
    snprintf(caps->vendor, sizeof(caps->vendor), "%s", desc.vendor);
    snprintf(caps->version, sizeof(caps->version), "%s", desc.version);
    snprintf(caps->description, sizeof(caps->description), "%s", desc.description);
    snprintf(caps->algorithms, sizeof(caps->algorithms), "%s", desc.algorithms);
    snprintf(caps->system_id, sizeof(caps->system_id), "%s", desc.system_id);
    memcpy(caps->device_unique_id, "slimvine", 8);
    caps->device_unique_id_len = 32;
    snprintf(caps->drm_type, sizeof(caps->drm_type), "%s", backend.drm_type());
    caps->svp_version = backend.svp_version();
    caps->flags = backend.secure_video() ? ATL_DRM_CAP_SECURE_PIPELINE : 0;
    caps->priority = desc.priority;
    return 0;
}

void *create_provider(const char *uuid, char *err, size_t errn) {
    if (!uuid_matches(uuid)) {
        set_error(err, errn, "slimvine: unsupported UUID");
        return nullptr;
    }
    const ProviderDescriptor &desc = descriptor();
    ProviderState *state = new ProviderState();
    state->key_system = desc.key_system;
    slimvine::EventSink events;
    events.user = state;
    events.message = on_message;
    events.keys = on_keys;
    events.closed = on_closed;
    state->cdm = Runtime::open(desc.backend(), events, err, errn ? errn : 1);
    if (!state->cdm) {
        delete state;
        return nullptr;
    }
    fprintf(stderr, "SLIMVINE: provider %s active for %s, svpVersion=%d\n", desc.name,
            desc.key_system, desc.backend().svp_version());
    return state;
}

void destroy_provider(void *instance) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state) {
        return;
    }
    if (state->cdm) {
        state->cdm->close();
    }
    delete state;
}

int open_session(void *instance, const uint8_t *sid, size_t sid_len, char *err, size_t errn) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state || !sid || sid_len == 0) {
        set_error(err, errn, "slimvine: invalid session id");
        return ATL_DRM_ERR_INVALID;
    }
    std::lock_guard<std::mutex> lock(state->sessions_mu);
    state->sessions[sid_key(sid, sid_len)] = "";
    return 0;
}

void close_session(void *instance, const uint8_t *sid, size_t sid_len) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state || !sid || sid_len == 0) {
        return;
    }
    std::string key = sid_key(sid, sid_len);
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        auto found = state->sessions.find(key);
        if (found == state->sessions.end()) {
            return;
        }
        cdm_sid = found->second;
        state->sessions.erase(found);
        state->request_types.erase(key);
    }
    if (!cdm_sid.empty() && state->cdm) {
        char ignored[256] = "";
        state->cdm->close_session(cdm_sid.c_str(), ignored, sizeof(ignored));
    }
}

int get_key_request(void *instance, const uint8_t *sid, size_t sid_len, const uint8_t *init,
                    size_t init_len, const char *mime_type, int key_type,
                    const char *const *optional_params, char *err, size_t errn, uint8_t **out,
                    size_t *out_len) {
    (void) optional_params;
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (out) {
        *out = nullptr;
    }
    if (out_len) {
        *out_len = 0;
    }
    if (!state || !state->cdm || !sid || sid_len == 0) {
        set_error(err, errn, "slimvine: invalid provider/session");
        return ATL_DRM_ERR_INVALID;
    }
    std::string key = sid_key(sid, sid_len);

    std::string existing_cdm;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        auto found = state->sessions.find(key);
        if (found != state->sessions.end()) {
            existing_cdm = found->second;
        }
    }
    if (!existing_cdm.empty()) {
        std::vector<uint8_t> message;
        bool renewal = false;
        {
            std::lock_guard<std::mutex> lock(state->message_mu);
            if (state->message_type == 1 && state->message_sid == existing_cdm &&
                !state->message.empty()) {
                message = state->message;
                state->message.clear();
                state->message_type = -1;
                renewal = true;
            }
        }
        if (!renewal) {
            set_error(err, errn, "slimvine: no pending renewal for session");
            return ATL_DRM_ERR_INVALID;
        }
        {
            std::lock_guard<std::mutex> lock(state->sessions_mu);
            state->request_types[key] = ATL_DRM_REQUEST_RENEWAL;
        }
        uint8_t *copy = static_cast<uint8_t *>(malloc(message.size()));
        if (!copy) {
            set_error(err, errn, "out of memory");
            return ATL_DRM_ERR_INTERNAL;
        }
        memcpy(copy, message.data(), message.size());
        if (out) {
            *out = copy;
        }
        if (out_len) {
            *out_len = message.size();
        }
        fprintf(stderr, "SLIMVINE: renewal key request cdm=%s request=%zu bytes\n",
                existing_cdm.c_str(), message.size());
        return 0;
    }

    {
        std::lock_guard<std::mutex> lock(state->message_mu);
        state->message.clear();
        state->message_type = -1;
    }
    char cdm_sid[256] = "";
    char cdm_error[256] = "";
    const char *init_type =
        (mime_type && (strstr(mime_type, "webm") || strstr(mime_type, "WebM"))) ? "webm"
                                                                               : "cenc";
    if (getenv("SLIMVINE_DEBUG_DECRYPT")) {
        fprintf(stderr,
                "SLIMVINE: get_key_request mime=%s init=%zu key_type=%d type=%s first=",
                mime_type ? mime_type : "-", init_len, key_type, init_type);
        for (size_t i = 0; i < init_len && i < 16; i++) {
            fprintf(stderr, "%02x", init[i]);
        }
        fprintf(stderr, "\n");
    }
    int persistent = key_type == 2 ? 1 : 0; /* KEY_TYPE_OFFLINE */
    if (state->cdm->create_session(persistent, init_type,
                                   init_len ? init : nullptr,
                                   static_cast<uint32_t>(init_len), cdm_sid, sizeof(cdm_sid),
                                   cdm_error, sizeof(cdm_error)) != 0) {
        set_error(err, errn,
                  cdm_error[0] ? cdm_error : "create session failed");
        fprintf(stderr, "SLIMVINE: create_session failed: %s\n",
                cdm_error[0] ? cdm_error : "?");
        return ATL_DRM_ERR_INTERNAL;
    }
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        state->sessions[key] = cdm_sid;
        state->request_types[key] = ATL_DRM_REQUEST_INITIAL;
    }
    fprintf(stderr, "SLIMVINE: CDM session %s\n", cdm_sid);
    std::vector<uint8_t> message;
    {
        std::lock_guard<std::mutex> lock(state->message_mu);
        message = state->message;
    }
    if (message.empty()) {
        set_error(err, errn, "CDM produced no key request");
        return ATL_DRM_ERR_INTERNAL;
    }
    uint8_t *copy = static_cast<uint8_t *>(malloc(message.size()));
    if (!copy) {
        set_error(err, errn, "out of memory");
        return ATL_DRM_ERR_INTERNAL;
    }
    memcpy(copy, message.data(), message.size());
    if (out) {
        *out = copy;
    }
    if (out_len) {
        *out_len = message.size();
    }
    fprintf(stderr, "SLIMVINE: startSession cdm=%s request=%zu bytes\n", cdm_sid,
            message.size());
    return 0;
}

int provide_key_response(void *instance, const uint8_t *sid, size_t sid_len,
                         const uint8_t *response, size_t response_len, char *err, size_t errn,
                         uint8_t **out, size_t *out_len) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (out) {
        *out = nullptr;
    }
    if (out_len) {
        *out_len = 0;
    }
    if (!state || !state->cdm || !sid || sid_len == 0) {
        set_error(err, errn, "slimvine: invalid provider/session");
        return ATL_DRM_ERR_INVALID;
    }
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        auto found = state->sessions.find(sid_key(sid, sid_len));
        if (found == state->sessions.end() || found->second.empty()) {
            set_error(err, errn, "slimvine: unknown session");
            return ATL_DRM_ERR_INVALID;
        }
        cdm_sid = found->second;
    }
    char cdm_error[256] = "";
    if (state->cdm->update_session(cdm_sid.c_str(), response,
                                   static_cast<uint32_t>(response_len), cdm_error,
                                   sizeof(cdm_error)) != 0) {
        set_error(err, errn,
                  cdm_error[0] ? cdm_error : "update session failed");
        fprintf(stderr, "SLIMVINE: update_session failed: %s\n",
                cdm_error[0] ? cdm_error : "?");
        return ATL_DRM_ERR_INTERNAL;
    }
    fprintf(stderr, "SLIMVINE: license accepted for %s, usable=%d\n", cdm_sid.c_str(),
            state->has_usable.load() ? 1 : 0);
    return 0;
}

void set_event_callback(void *instance, atl_drm_event_fn fn, void *user) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state) {
        return;
    }
    std::lock_guard<std::mutex> lock(state->event_mu);
    state->event_fn = fn;
    state->event_user = user;
}

int last_key_request_type(void *instance, const uint8_t *sid, size_t sid_len) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state || !sid || sid_len == 0) {
        return ATL_DRM_REQUEST_INITIAL;
    }
    std::lock_guard<std::mutex> lock(state->sessions_mu);
    auto found = state->request_types.find(sid_key(sid, sid_len));
    return found == state->request_types.end() ? ATL_DRM_REQUEST_INITIAL : found->second;
}

int query_key_status(void *instance, const uint8_t *sid, size_t sid_len, char *out,
                     size_t out_n, char *err, size_t errn) {
    (void) instance;
    (void) sid;
    (void) sid_len;
    (void) err;
    (void) errn;
    if (!out || out_n == 0) {
        return ATL_DRM_ERR_INVALID;
    }
    snprintf(out, out_n,
             "LicenseDurationRemaining=2147483647;PlaybackDurationRemaining=2147483647");
    return 0;
}

int remove_keys(void *instance, const uint8_t *sid, size_t sid_len) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state || !sid || sid_len == 0) {
        return ATL_DRM_ERR_INVALID;
    }
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        auto found = state->sessions.find(sid_key(sid, sid_len));
        if (found != state->sessions.end()) {
            cdm_sid = found->second;
        }
    }
    if (!cdm_sid.empty() && state->cdm) {
        char ignored[256] = "";
        state->cdm->remove_session(cdm_sid.c_str(), ignored, sizeof(ignored));
    }
    return 0;
}

int decrypt_sample(void *instance, const atl_drm_sample *sample,
                   atl_drm_decrypt_result *result, char *err, size_t errn) {
    ProviderState *state = static_cast<ProviderState *>(instance);
    if (!state || !state->cdm || !sample || !result) {
        set_error(err, errn, "slimvine: invalid decrypt arguments");
        return ATL_DRM_ERR_INVALID;
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    result->abi_version = ATL_DRM_ABI_VERSION;
    if (sample->mode == 2) {
        set_error(err, errn, "AES-CBC/cbcs not supported by this webOS CDM backend");
        return ATL_DRM_ERR_UNSUPPORTED;
    }
    std::string cdm_sid;
    {
        std::lock_guard<std::mutex> lock(state->sessions_mu);
        auto found = state->sessions.find(sid_key(sample->sid, sample->sid_len));
        if (found == state->sessions.end() || found->second.empty()) {
            set_error(err, errn, "slimvine: unknown session");
            return ATL_DRM_ERR_INVALID;
        }
        cdm_sid = found->second;
    }
    (void) cdm_sid;
    uint8_t iv16[16] = {0};
    if (sample->iv && sample->iv_len) {
        size_t n = sample->iv_len < 16 ? sample->iv_len : 16;
        memcpy(iv16, sample->iv, n);
    }
    std::vector<uint32_t> subsamples;
    SampleDescriptor descriptor_sample = {};
    /* The secure-pipeline metadata contract uses a fixed zero timestamp. */
    descriptor_sample.pts_us = 0;
    descriptor_sample.crypt_blocks = sample->crypt_blocks;
    descriptor_sample.skip_blocks = sample->skip_blocks;
    if (sample->mode == ATL_DRM_CRYPTO_UNENCRYPTED || sample->data_len == 0) {
        subsamples.resize(2);
        subsamples[0] = static_cast<uint32_t>(sample->data_len);
        subsamples[1] = 0;
        descriptor_sample.scheme = 1;
        descriptor_sample.iv = iv16;
        descriptor_sample.iv_len = 16;
        descriptor_sample.subsamples = subsamples.data();
        descriptor_sample.subsample_count = 1;
        descriptor_sample.key_id = nullptr;
        descriptor_sample.key_id_len = 0;
    } else {
        if (sample->num_subsamples <= 0 || sample->num_subsamples > 4096 ||
            !sample->clear_bytes || !sample->enc_bytes) {
            set_error(err, errn, "slimvine: invalid subsample info");
            return ATL_DRM_ERR_INVALID;
        }
        uint64_t covered = 0;
        subsamples.resize(static_cast<size_t>(sample->num_subsamples) * 2);
        for (int i = 0; i < sample->num_subsamples; i++) {
            if (sample->clear_bytes[i] < 0 || sample->enc_bytes[i] < 0) {
                set_error(err, errn, "slimvine: negative subsample length");
                return ATL_DRM_ERR_INVALID;
            }
            subsamples[i * 2] = static_cast<uint32_t>(sample->clear_bytes[i]);
            subsamples[i * 2 + 1] = static_cast<uint32_t>(sample->enc_bytes[i]);
            covered += static_cast<uint64_t>(sample->clear_bytes[i]) +
                       static_cast<uint64_t>(sample->enc_bytes[i]);
        }
        if (covered != sample->data_len) {
            char message[128];
            snprintf(message, sizeof(message), "subsamples cover %llu bytes, sample is %zu",
                     static_cast<unsigned long long>(covered), sample->data_len);
            set_error(err, errn, message);
            return ATL_DRM_ERR_INVALID;
        }
        descriptor_sample.scheme = 1;
        descriptor_sample.iv = iv16;
        descriptor_sample.iv_len = 16;
        descriptor_sample.subsamples = subsamples.data();
        descriptor_sample.subsample_count = static_cast<uint32_t>(sample->num_subsamples);
        descriptor_sample.key_id = sample->key;
        descriptor_sample.key_id_len = static_cast<uint32_t>(sample->key_len);
    }
    static std::atomic<unsigned long> video_calls{0}, audio_calls{0};
    unsigned long call_no = sample->video ? ++video_calls : ++audio_calls;
    uint8_t *output = nullptr;
    uint32_t output_size = 0;
    int rc = state->cdm->decrypt(sample->video ? 1 : 0, descriptor_sample, sample->data,
                                 static_cast<uint32_t>(sample->data_len), &output, &output_size);
    if (getenv("SLIMVINE_DEBUG_DECRYPT") &&
        ((sample->video && (call_no <= 3 || call_no % 250 == 0)) ||
         (!sample->video && (call_no <= 3 || call_no % 500 == 0)))) {
        fprintf(stderr,
                "SLIMVINE: decrypt#%lu video=%d rc=%d mode=%d in=%zu out=%u pts=%lld\n",
                call_no, sample->video ? 1 : 0, rc, static_cast<int>(sample->mode),
                sample->data_len, output_size, static_cast<long long>(sample->pts_us));
    }
    if (rc != 0) {
        char message[128];
        snprintf(message, sizeof(message),
                 "cdm decrypt failed rc=%d (mode=%d video=%d size=%zu)", rc,
                 static_cast<int>(sample->mode), sample->video ? 1 : 0, sample->data_len);
        set_error(err, errn, message);
        fprintf(stderr, "SLIMVINE: %s\n", message);
        return ATL_DRM_ERR_DECRYPT;
    }
    const ModuleBackend &backend = descriptor().backend();
    result->data = output;
    result->data_len = output_size;
    result->output_mode =
        (sample->video && backend.secure_video()) ? ATL_DRM_OUTPUT_SECURE_PIPELINE
                                                  : ATL_DRM_OUTPUT_CLEAR;
    snprintf(result->drm_type, sizeof(result->drm_type), "%s", backend.drm_type());
    result->svp_version = backend.svp_version();
    return 0;
}

void free_bytes(void *, void *pointer) { free(pointer); }

void set_log(void *, atl_drm_log_fn, void *) {}

} // namespace

extern "C" __attribute__((visibility("default"))) const atl_drm_provider *
atl_drm_provider_get(uint32_t abi_version) {
    static const atl_drm_provider provider = {
        sizeof(atl_drm_provider),
        ATL_DRM_ABI_VERSION,
        slimvine::slimvine_provider_descriptor().name,
        probe_provider,
        create_provider,
        destroy_provider,
        open_session,
        close_session,
        get_key_request,
        provide_key_response,
        query_key_status,
        remove_keys,
        decrypt_sample,
        free_bytes,
        set_log,
        set_event_callback,
        last_key_request_type,
    };
    return abi_version == ATL_DRM_ABI_VERSION ? &provider : nullptr;
}
