/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cdm_runtime.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "log.h"

namespace slimvine {

namespace {

std::atomic<uint32_t> g_promise_id{1};

void make_dirs(const std::string &path) {
    for (size_t i = 1; i <= path.size(); i++) {
        if (i == path.size() || path[i] == '/') {
            mkdir(path.substr(0, i).c_str(), 0700);
        }
    }
}

std::string hex_prefix(const uint8_t *data, uint32_t size) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint32_t i = 0; i < size && i < 32; i++) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 15]);
    }
    return out;
}

int wire_key_state(cdm::KeyStatus status) {
    switch (status) {
    case cdm::kUsable:
        return kKeyUsable;
    case cdm::kExpired:
        return kKeyExpired;
    case cdm::kReleased:
        return kKeyReleased;
    case cdm::kOutputRestricted:
        return kKeyOutputRestricted;
    case cdm::kOutputDownscaled:
        return kKeyOutputDownscaled;
    case cdm::kStatusPending:
        return kKeyPending;
    default:
        return kKeyInternalError;
    }
}

class MemoryBuffer final : public cdm::Buffer {
public:
    explicit MemoryBuffer(uint32_t capacity)
        : data_(static_cast<uint8_t *>(malloc(capacity ? capacity : 1))),
          capacity_(data_ ? capacity : 0) {}

    void Destroy() override {
        free(data_);
        delete this;
    }
    uint32_t Capacity() const override { return capacity_; }
    uint8_t *Data() override { return data_; }
    void SetSize(uint32_t size) override { size_ = size <= capacity_ ? size : capacity_; }
    uint32_t Size() const override { return size_; }

private:
    ~MemoryBuffer() override {}
    uint8_t *data_;
    uint32_t capacity_;
    uint32_t size_ = 0;
};

class BlockBuffer final : public cdm::DecryptedBlock {
public:
    void SetDecryptedBuffer(cdm::Buffer *buffer) override { buffer_ = buffer; }
    cdm::Buffer *DecryptedBuffer() override { return buffer_; }
    void SetTimestamp(int64_t timestamp) override { timestamp_ = timestamp; }
    int64_t Timestamp() const override { return timestamp_; }

    cdm::Buffer *buffer_ = nullptr;
    int64_t timestamp_ = 0;
};

} // namespace

const char *default_storage_root() {
    const char *value = getenv("ATL_DRM_STORAGE_DIR");
    if (!value || !*value) {
        value = getenv("SLIMVINE_CDM_DIR");
    }
    return value && *value ? value : "/tmp/slimvine-cdm";
}

struct Runtime::TaskQueue {
    using Job = std::function<void()>;

    TaskQueue() : thread_([this] { loop(); }) {}

    ~TaskQueue() {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }

    void post(int64_t delay_ms, Job job) {
        auto due = std::chrono::steady_clock::now() +
                   std::chrono::milliseconds(delay_ms > 0 ? delay_ms : 0);
        {
            std::lock_guard<std::mutex> guard(mutex_);
            jobs_.emplace(std::make_pair(due, ++sequence_), std::move(job));
        }
        cv_.notify_all();
    }

    void loop() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!stopping_) {
            if (jobs_.empty()) {
                cv_.wait(lock);
                continue;
            }
            auto next = jobs_.begin();
            if (next->first.first > std::chrono::steady_clock::now()) {
                cv_.wait_until(lock, next->first.first);
                continue;
            }
            Job job = std::move(next->second);
            jobs_.erase(next);
            lock.unlock();
            job();
            lock.lock();
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::map<std::pair<std::chrono::steady_clock::time_point, uint64_t>, Job> jobs_;
    uint64_t sequence_ = 0;
    bool stopping_ = false;
    std::thread thread_;
};

struct Runtime::FileObject final : public cdm::FileIO {
    FileObject(Runtime *runtime, cdm::FileIOClient *client)
        : runtime_(runtime), client_(client) {}

    void Open(const char *file_name, uint32_t file_name_size) override {
        std::string safe;
        for (uint32_t i = 0; i < file_name_size; i++) {
            char ch = file_name[i];
            safe.push_back((isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' ||
                            ch == '_')
                               ? ch
                               : '_');
        }
        if (safe.empty()) {
            safe = "_";
        }
        path_ = runtime_->directory_ + "/" + safe;
        slimvine_log("[cdm] file %s", path_.c_str());
        post([this] { client_->OnOpenComplete(cdm::FileIOClient::Status::kSuccess); });
    }

    void Read() override {
        post([this] {
            std::vector<uint8_t> contents;
            FILE *file = fopen(path_.c_str(), "rb");
            if (file) {
                uint8_t chunk[4096];
                size_t got = 0;
                while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) {
                    contents.insert(contents.end(), chunk, chunk + got);
                }
                fclose(file);
            }
            slimvine_log("[cdm] file %s read: %zu bytes", path_.c_str(), contents.size());
            client_->OnReadComplete(cdm::FileIOClient::Status::kSuccess,
                                    contents.empty() ? nullptr : contents.data(),
                                    static_cast<uint32_t>(contents.size()));
        });
    }

    void Write(const uint8_t *data, uint32_t data_size) override {
        std::vector<uint8_t> copy;
        if (data && data_size) {
            copy.assign(data, data + data_size);
        }
        post([this, copy] {
            bool ok = false;
            if (copy.empty()) {
                ok = unlink(path_.c_str()) == 0 || errno == ENOENT;
            } else {
                std::string temporary = path_ + ".tmp";
                FILE *file = fopen(temporary.c_str(), "wb");
                ok = file && fwrite(copy.data(), 1, copy.size(), file) == copy.size();
                if (file && fclose(file) != 0) {
                    ok = false;
                }
                ok = ok && rename(temporary.c_str(), path_.c_str()) == 0;
            }
            slimvine_log("[cdm] file %s written: %zu bytes%s", path_.c_str(), copy.size(),
                         ok ? "" : " (error)");
            client_->OnWriteComplete(ok ? cdm::FileIOClient::Status::kSuccess
                                        : cdm::FileIOClient::Status::kError);
        });
    }

    void Close() override {
        FileObject *self = this;
        runtime_->tasks_->post(0, [self] { delete self; });
    }

private:
    void post(std::function<void()> job) {
        Runtime *runtime = runtime_;
        runtime->tasks_->post(0, [runtime, job] {
            std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
            job();
        });
    }

    Runtime *runtime_;
    cdm::FileIOClient *client_;
    std::string path_;
};

Runtime::Runtime(const ModuleBackend &backend, const EventSink &events)
    : backend_(backend), events_(events) {}

Runtime::~Runtime() {
    if (tasks_) {
        delete tasks_;
        tasks_ = nullptr;
    }
    bool had_module = module_ != nullptr;
    if (module_) {
        std::lock_guard<std::recursive_mutex> lock(call_mutex_);
        module_->Destroy();
        module_ = nullptr;
    }
    if (had_module) {
        slimvine_log("[cdm] %s: instance destroyed", backend_.key_system());
    }
}

Runtime *Runtime::open(const ModuleBackend &backend, const EventSink &events,
                       char *err, size_t errn) {
    if (!backend.available()) {
        if (err && errn) {
            snprintf(err, errn, "%s CDM not available", backend.key_system());
        }
        return nullptr;
    }
    Runtime *runtime = new Runtime(backend, events);
    std::string root = default_storage_root();
    runtime->directory_ = root + "/" + backend.key_system();
    make_dirs(runtime->directory_);
    backend.prepare_environment(root);
    runtime->tasks_ = new TaskQueue();

    int64_t started = slimvine_now_ns();
    cdm::Module11 *module = backend.create_instance(*runtime, root, err, errn);
    if (!module) {
        delete runtime;
        return nullptr;
    }
    runtime->module_ = module;

    {
        std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
        runtime->module_->Initialize(backend.allow_distinctive_identifier(),
                                     backend.allow_persistent_state(), true);
    }
    {
        std::unique_lock<std::mutex> lock(runtime->state_mutex_);
        runtime->state_cv_.wait_for(lock, std::chrono::seconds(15),
                                    [runtime] { return runtime->initialized_; });
    }
    if (!runtime->initialized_ || !runtime->init_ok_) {
        if (err && errn) {
            snprintf(err, errn, "Initialize %s",
                     runtime->initialized_ ? "failed" : "no response");
        }
        slimvine_log("[cdm] %s: %s", backend.key_system(), err && errn ? err : "initialize failed");
        backend.mark_failed();
        runtime->close();
        return nullptr;
    }
    backend.mark_ready();
    slimvine_log("[cdm] %s: instance v%d ready after %.0f ms", backend.key_system(),
                 runtime->module_version_, (slimvine_now_ns() - started) / 1e6);
    return runtime;
}

void Runtime::close() {
    std::set<std::string> open_sessions;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        open_sessions = sessions_;
    }
    for (const std::string &sid : open_sessions) {
        char ignored[128] = "";
        close_session(sid.c_str(), ignored, sizeof(ignored));
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        closed_ = true;
    }
    delete this;
}

const char *Runtime::key_system() const { return backend_.key_system(); }
const char *Runtime::drm_type() const { return backend_.drm_type(); }
int Runtime::svp_version() const { return backend_.svp_version(); }
bool Runtime::secure_video() const { return backend_.secure_video(); }

void *Runtime::host_interface(int version) {
    switch (version) {
    case 7:
        return static_cast<cdm::Host7 *>(this);
    case 8:
        return static_cast<cdm::Host8 *>(this);
    case 10:
        return static_cast<cdm::Host10 *>(this);
    case 11:
        return static_cast<cdm::Host11 *>(this);
    default:
        return nullptr;
    }
}

void Runtime::settle(uint32_t promise_id, bool ok, const std::string &sid,
                     const std::string &error) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    auto it = promises_.find(promise_id);
    if (it == promises_.end() || it->second.done) {
        return;
    }
    it->second.done = true;
    it->second.ok = ok;
    it->second.sid = sid;
    it->second.err = error;
    if (ok && !sid.empty()) {
        sessions_.insert(sid);
    }
    state_cv_.notify_all();
}

int Runtime::run_promise(const char *what, const std::function<void(uint32_t)> &start,
                         int timeout_ms, std::string *sid, char *err, size_t errn) {
    uint32_t id = g_promise_id.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (closed_ || !module_) {
            if (err && errn) {
                snprintf(err, errn, "CDM closed");
            }
            return -1;
        }
        promises_[id];
    }
    {
        std::lock_guard<std::recursive_mutex> lock(call_mutex_);
        start(id);
    }
    std::unique_lock<std::mutex> lock(state_mutex_);
    bool done = state_cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                   [this, id] { return promises_[id].done; });
    Promise result = promises_[id];
    promises_.erase(id);
    lock.unlock();
    if (!done) {
        if (err && errn) {
            snprintf(err, errn, "%s: no response from CDM", what);
        }
        slimvine_log("[cdm] %s: no response after %d ms", what, timeout_ms);
        return -1;
    }
    if (!result.ok) {
        if (err && errn) {
            snprintf(err, errn, "%s", result.err.empty() ? what : result.err.c_str());
        }
        slimvine_log("[cdm] %s rejected: %s", what, result.err.c_str());
        return -1;
    }
    if (sid) {
        *sid = result.sid;
    }
    return 0;
}

void Runtime::handle_message(const char *session_id, uint32_t session_id_size,
                             int message_type, const char *message, uint32_t message_size) {
    std::string sid(session_id ? session_id : "", session_id ? session_id_size : 0);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!sid.empty() && sessions_.find(sid) == sessions_.end()) {
            last_new_session_id_ = sid;
            new_session_seq_++;
        }
    }
    slimvine_log("[cdm] %s: message type %d, %u bytes", sid.c_str(), message_type,
                 static_cast<unsigned>(message_size));
    if (closed_ || !events_.message) {
        return;
    }
    events_.message(events_.user, sid.c_str(), message_type,
                    reinterpret_cast<const uint8_t *>(message), message_size);
}

void Runtime::reject_promise(uint32_t promise_id, uint32_t kind_code, uint32_t system_code,
                             const char *message, uint32_t message_size, const char *kind) {
    char text[256];
    snprintf(text, sizeof(text), "%.*s (%s %u, code %u)",
             static_cast<int>(message ? message_size : 0), message ? message : "", kind,
             static_cast<unsigned>(kind_code), static_cast<unsigned>(system_code));
    settle(promise_id, false, "", text);
}

int Runtime::set_certificate(const uint8_t *data, uint32_t size, char *err, size_t errn) {
    return run_promise(
        "SetServerCertificate",
        [this, data, size](uint32_t id) { module_->SetServerCertificate(id, data, size); },
        10000, nullptr, err, errn);
}

int Runtime::create_session(int persistent, const char *init_type, const uint8_t *data,
                            uint32_t size, char *sid, size_t sidn, char *err, size_t errn) {
    cdm::InitDataType type;
    if (!init_type || !strcmp(init_type, "cenc")) {
        type = cdm::kCenc;
    } else if (!strcmp(init_type, "keyids")) {
        type = cdm::kKeyIds;
    } else if (!strcmp(init_type, "webm")) {
        type = cdm::kWebM;
    } else {
        if (err && errn) {
            snprintf(err, errn, "init data %s not supported", init_type ? init_type : "-");
        }
        return -1;
    }
    cdm::SessionType session_type =
        persistent ? cdm::kPersistentLicense : cdm::kTemporary;
    uint64_t sequence_before = 0;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        sequence_before = new_session_seq_;
    }
    std::string created;
    int64_t started = slimvine_now_ns();
    int rc = run_promise(
        "CreateSessionAndGenerateRequest",
        [this, session_type, type, data, size](uint32_t id) {
            module_->CreateSessionAndGenerateRequest(id, session_type, type, data, size);
        },
        20000, &created, err, errn);
    if (rc == 0 && created.empty()) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (new_session_seq_ != sequence_before && !last_new_session_id_.empty()) {
            created = last_new_session_id_;
            sessions_.insert(created);
        } else {
            if (err && errn) {
                snprintf(err, errn, "CDM returned no session ID");
            }
            rc = -1;
        }
    }
    if (rc == 0) {
        if (sid && sidn) {
            snprintf(sid, sidn, "%s", created.c_str());
        }
        slimvine_log("[cdm] %s: session %s (%s, %u bytes init data) after %.0f ms",
                     backend_.key_system(), created.c_str(), init_type ? init_type : "cenc",
                     static_cast<unsigned>(size), (slimvine_now_ns() - started) / 1e6);
    }
    return rc;
}

int Runtime::load_session(const char *sid, char *err, size_t errn) {
    std::string loaded;
    return run_promise(
        "LoadSession",
        [this, sid](uint32_t id) {
            module_->LoadSession(id, cdm::kPersistentLicense, sid,
                                 static_cast<uint32_t>(strlen(sid)));
        },
        20000, &loaded, err, errn);
}

int Runtime::update_session(const char *sid, const uint8_t *data, uint32_t size,
                            char *err, size_t errn) {
    int64_t started = slimvine_now_ns();
    int rc = run_promise(
        "UpdateSession",
        [this, sid, data, size](uint32_t id) {
            module_->UpdateSession(id, sid, static_cast<uint32_t>(strlen(sid)), data, size);
        },
        20000, nullptr, err, errn);
    if (rc == 0) {
        slimvine_log("[cdm] %s: license (%u bytes) accepted after %.0f ms", sid,
                     static_cast<unsigned>(size), (slimvine_now_ns() - started) / 1e6);
    }
    return rc;
}

int Runtime::close_session(const char *sid, char *err, size_t errn) {
    int rc = run_promise(
        "CloseSession",
        [this, sid](uint32_t id) {
            module_->CloseSession(id, sid, static_cast<uint32_t>(strlen(sid)));
        },
        5000, nullptr, err, errn);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        sessions_.erase(sid);
    }
    return rc;
}

int Runtime::remove_session(const char *sid, char *err, size_t errn) {
    return run_promise(
        "RemoveSession",
        [this, sid](uint32_t id) {
            module_->RemoveSession(id, sid, static_cast<uint32_t>(strlen(sid)));
        },
        10000, nullptr, err, errn);
}

int Runtime::decrypt(int video, const SampleDescriptor &sample, const uint8_t *data,
                     uint32_t size, uint8_t **out, uint32_t *out_size) {
    cdm::InputBufferV2 in = {};
    in.data = data;
    in.data_size = size;

    std::string fallback_key;
    if (!sample.key_id || !sample.key_id_len) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!usable_key_ids_.empty()) {
            fallback_key = usable_key_ids_.front();
        }
    }
    in.encryption_scheme = sample.scheme == 2   ? cdm::EncryptionScheme::kCbcs
                           : sample.scheme == 1 ? cdm::EncryptionScheme::kCenc
                                                : cdm::EncryptionScheme::kUnencrypted;
    in.key_id = sample.key_id && sample.key_id_len
                    ? sample.key_id
                    : reinterpret_cast<const uint8_t *>(fallback_key.data());
    in.key_id_size = sample.key_id && sample.key_id_len
                         ? sample.key_id_len
                         : static_cast<uint32_t>(fallback_key.size());
    in.iv = sample.iv;
    in.iv_size = sample.iv ? sample.iv_len : 16;

    std::vector<cdm::SubsampleEntry> subsamples(sample.subsample_count);
    for (uint32_t i = 0; i < sample.subsample_count; i++) {
        subsamples[i].clear_bytes = sample.subsamples[2 * i];
        subsamples[i].cipher_bytes = sample.subsamples[2 * i + 1];
    }
    in.subsamples = subsamples.empty() ? nullptr : subsamples.data();
    in.num_subsamples = sample.subsample_count;
    in.pattern.crypt_byte_block = sample.crypt_blocks;
    in.pattern.skip_byte_block = sample.skip_blocks;
    in.timestamp = sample.pts_us;

    BlockBuffer block;
    cdm::Status status;
    {
        std::lock_guard<std::recursive_mutex> lock(call_mutex_);
        if (!module_) {
            return static_cast<int>(cdm::kDecryptError);
        }
        status = module_->Decrypt(in, &block,
                                  video ? cdm::kStreamTypeVideo : cdm::kStreamTypeAudio);
    }
    if (status != cdm::kSuccess || !block.buffer_) {
        if (block.buffer_) {
            block.buffer_->Destroy();
            block.buffer_ = nullptr;
        }
        return status != cdm::kSuccess ? static_cast<int>(status)
                                       : static_cast<int>(cdm::kDecryptError);
    }
    uint32_t length = block.buffer_->Size();
    uint8_t *copy = static_cast<uint8_t *>(malloc(length ? length : 1));
    if (copy && length) {
        memcpy(copy, block.buffer_->Data(), length);
    }
    block.buffer_->Destroy();
    block.buffer_ = nullptr;
    if (!copy) {
        return static_cast<int>(cdm::kDecryptError);
    }
    *out = copy;
    *out_size = length;
    return 0;
}

/* Host callbacks. */

cdm::Buffer *Runtime::Allocate(uint32_t capacity) { return new MemoryBuffer(capacity); }

void Runtime::SetTimer(int64_t delay_ms, void *context) {
    Runtime *runtime = this;
    tasks_->post(delay_ms, [runtime, context] {
        std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
        if (runtime->module_) {
            runtime->module_->TimerExpired(context);
        }
    });
}

cdm::Time Runtime::GetCurrentWallTime() {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
}

void Runtime::OnInitialized(bool success) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    initialized_ = true;
    init_ok_ = success;
    state_cv_.notify_all();
}

void Runtime::OnResolveKeyStatusPromise(uint32_t promise_id, cdm::KeyStatus) {
    settle(promise_id, true, "", "");
}

void Runtime::OnResolveNewSessionPromise(uint32_t promise_id, const char *session_id,
                                         uint32_t session_id_size) {
    std::string sid(session_id ? session_id : "", session_id ? session_id_size : 0);
    slimvine_log("[cdm] promise %u: session \"%s\"", static_cast<unsigned>(promise_id),
                 sid.c_str());
    if (sid.empty()) {
        settle(promise_id, false, "", "SessionNotFound");
    } else {
        settle(promise_id, true, sid, "");
    }
}

void Runtime::OnResolvePromise(uint32_t promise_id) {
    slimvine_log("[cdm] promise %u resolved", static_cast<unsigned>(promise_id));
    settle(promise_id, true, "", "");
}

void Runtime::OnRejectPromise(uint32_t promise_id, cdm::Error7 error, uint32_t system_code,
                              const char *error_message, uint32_t error_message_size) {
    reject_promise(promise_id, static_cast<uint32_t>(error), system_code, error_message,
                   error_message_size, "error");
}

void Runtime::OnRejectPromise(uint32_t promise_id, cdm::Error8 error, uint32_t system_code,
                              const char *error_message, uint32_t error_message_size) {
    reject_promise(promise_id, static_cast<uint32_t>(error), system_code, error_message,
                   error_message_size, "error");
}

void Runtime::OnRejectPromise(uint32_t promise_id, cdm::Exception exception,
                              uint32_t system_code, const char *error_message,
                              uint32_t error_message_size) {
    reject_promise(promise_id, static_cast<uint32_t>(exception), system_code, error_message,
                   error_message_size, "exception");
}

void Runtime::OnSessionMessage(const char *session_id, uint32_t session_id_size,
                               cdm::MessageType message_type, const char *message,
                               uint32_t message_size, const char *,
                               uint32_t) {
    handle_message(session_id, session_id_size, static_cast<int>(message_type), message,
                   message_size);
}

void Runtime::OnSessionMessage(const char *session_id, uint32_t session_id_size,
                               cdm::MessageType message_type, const char *message,
                               uint32_t message_size) {
    handle_message(session_id, session_id_size, static_cast<int>(message_type), message,
                   message_size);
}

void Runtime::OnSessionKeysChange(const char *session_id, uint32_t session_id_size,
                                  bool has_additional_usable_key,
                                  const cdm::KeyInformation *keys_info,
                                  uint32_t keys_info_count) {
    std::string sid(session_id ? session_id : "", session_id ? session_id_size : 0);
    std::vector<KeyRecord> records(keys_info_count);
    std::string summary;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        for (uint32_t i = 0; i < keys_info_count; i++) {
            records[i].id = keys_info[i].key_id;
            records[i].len = keys_info[i].key_id_size;
            records[i].state = wire_key_state(keys_info[i].status);
            summary += " " + hex_prefix(keys_info[i].key_id, keys_info[i].key_id_size) + "=" +
                       std::to_string(records[i].state);
            std::string key(reinterpret_cast<const char *>(keys_info[i].key_id),
                            keys_info[i].key_id_size);
            auto found = std::find(usable_key_ids_.begin(), usable_key_ids_.end(), key);
            if (records[i].state == kKeyUsable && found == usable_key_ids_.end()) {
                usable_key_ids_.push_back(key);
            } else if (records[i].state != kKeyUsable && found != usable_key_ids_.end()) {
                usable_key_ids_.erase(found);
            }
        }
    }
    slimvine_log("[cdm] %s: keys%s%s", sid.c_str(), summary.c_str(),
                 has_additional_usable_key ? " (+new)" : "");
    if (closed_ || !events_.keys) {
        return;
    }
    events_.keys(events_.user, sid.c_str(), records.empty() ? nullptr : records.data(),
                 static_cast<int>(keys_info_count));
}

void Runtime::OnExpirationChange(const char *session_id, uint32_t session_id_size,
                                 cdm::Time new_expiry_time) {
    slimvine_log("[cdm] %.*s: expires %.0f", static_cast<int>(session_id_size), session_id,
                 new_expiry_time);
}

void Runtime::OnSessionClosed(const char *session_id, uint32_t session_id_size) {
    std::string sid(session_id ? session_id : "", session_id ? session_id_size : 0);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        sessions_.erase(sid);
    }
    slimvine_log("[cdm] %s: closed", sid.c_str());
    if (closed_ || !events_.closed) {
        return;
    }
    events_.closed(events_.user, sid.c_str());
}

void Runtime::OnLegacySessionError(const char *, uint32_t, cdm::Error7, uint32_t,
                                   const char *, uint32_t) {}

void Runtime::OnLegacySessionError(const char *, uint32_t, cdm::Error8, uint32_t,
                                   const char *, uint32_t) {}

void Runtime::SendPlatformChallenge(const char *, uint32_t, const char *, uint32_t) {
    Runtime *runtime = this;
    tasks_->post(0, [runtime] {
        std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
        if (runtime->module_) {
            cdm::PlatformChallengeResponse empty = {};
            runtime->module_->OnPlatformChallengeResponse(empty);
        }
    });
}

void Runtime::EnableOutputProtection(uint32_t) {}

void Runtime::QueryOutputProtectionStatus() {
    Runtime *runtime = this;
    tasks_->post(0, [runtime] {
        std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
        if (runtime->module_) {
            runtime->module_->OnQueryOutputProtectionStatus(
                cdm::kQuerySucceeded, cdm::kLinkTypeInternal, cdm::kProtectionHDCP);
        }
    });
}

void Runtime::OnDeferredInitializationDone(cdm::StreamType, cdm::Status) {}

cdm::FileIO *Runtime::CreateFileIO(cdm::FileIOClient *client) {
    if (module_version_ == 7) {
        return nullptr;
    }
    return new FileObject(this, client);
}

void Runtime::RequestStorageId(uint32_t version) {
    slimvine_log("[cdm] %s: storage ID v%u requested (empty)", backend_.key_system(),
                 static_cast<unsigned>(version));
    Runtime *runtime = this;
    tasks_->post(0, [runtime, version] {
        std::lock_guard<std::recursive_mutex> lock(runtime->call_mutex_);
        if (runtime->module_) {
            runtime->module_->OnStorageId(version, nullptr, 0);
        }
    });
}

void Runtime::ReportMetrics(cdm::MetricName, uint64_t) {}

extern "C" void *slimvine_cdm_host(int version, void *user) {
    Runtime *runtime = static_cast<Runtime *>(user);
    return runtime ? runtime->host_interface(version) : nullptr;
}

} // namespace slimvine
