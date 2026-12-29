// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone webOS Widevine CDM smoke test: session -> license request -> license update.
#include "cdm_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

struct Ctx {
    std::string sid;
    std::vector<uint8_t> message;
    int message_type = -1;
    int keys = 0;
    int usable = 0;
};

static void on_message(void *user, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    Ctx *ctx = static_cast<Ctx *>(user);
    if (msg && len) {
        ctx->message.assign(msg, msg + len);
    } else {
        ctx->message.clear();
    }
    ctx->message_type = type;
    if (!ctx->sid.empty()) {
        fprintf(stderr, "message sid=%s type=%d len=%u\n", sid, type, len);
    } else {
        ctx->sid = sid;
    }
}

static void on_keys(void *user, const char *sid, const slimvine::KeyRecord *keys, int count) {
    Ctx *ctx = static_cast<Ctx *>(user);
    ctx->keys++;
    for (int i = 0; i < count; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++) {
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        }
        fprintf(stderr, "key sid=%s id=%s status=%d\n", sid, id, keys[i].state);
        if (keys[i].state == slimvine::kKeyUsable) {
            ctx->usable++;
        }
    }
}

static void on_closed(void *, const char *sid) { fprintf(stderr, "closed sid=%s\n", sid); }

static std::vector<uint8_t> read_file(const char *path) {
    std::vector<uint8_t> out;
    FILE *file = fopen(path, "rb");
    if (!file) {
        return out;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size > 0) {
        out.resize(static_cast<size_t>(size));
        if (fread(out.data(), 1, out.size(), file) != out.size()) {
            out.clear();
        }
    }
    fclose(file);
    return out;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s PSSH_FILE LICENSE_URL REQ_OUT LIC_OUT\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    std::vector<uint8_t> init = read_file(argv[1]);
    if (init.empty()) {
        fprintf(stderr, "missing PSSH %s\n", argv[1]);
        return 2;
    }
    const char *dir = getenv("SLIMVINE_CDM_DIR");
    if (!dir) {
        dir = "/tmp/slimvine-cdm";
    }
    mkdir(dir, 0777);
    chmod(dir, 0777);

    Ctx ctx;
    slimvine::EventSink events;
    events.user = &ctx;
    events.message = on_message;
    events.keys = on_keys;
    events.closed = on_closed;
    char err[256] = "";
    fprintf(stderr, "supported=%d\n", slimvine::widevine_backend().available() ? 1 : 0);
    slimvine::Runtime *cdm =
        slimvine::Runtime::open(slimvine::widevine_backend(), events, err, sizeof(err));
    if (!cdm) {
        fprintf(stderr, "open failed: %s\n", err);
        return 1;
    }
    fprintf(stderr, "opened, svpVersion=%d\n", cdm->svp_version());
    char sid[256] = "";
    if (cdm->create_session(0, "cenc", init.data(), static_cast<uint32_t>(init.size()), sid,
                            sizeof(sid), err, sizeof(err)) != 0) {
        fprintf(stderr, "create_session failed: %s\n", err);
        cdm->close();
        return 1;
    }
    fprintf(stderr, "session=%s\n", sid);
    if (ctx.message.empty()) {
        fprintf(stderr, "no license request message\n");
        cdm->close();
        return 1;
    }
    FILE *request = fopen(argv[3], "wb");
    if (!request ||
        fwrite(ctx.message.data(), 1, ctx.message.size(), request) != ctx.message.size()) {
        fprintf(stderr, "write request failed\n");
        cdm->close();
        return 1;
    }
    fclose(request);
    fprintf(stderr, "request=%zu bytes (type %d)\n", ctx.message.size(), ctx.message_type);

    std::string command =
        "curl -k -sS --max-time 30 -X POST -H 'Content-Type: application/octet-stream' "
        "--data-binary @";
    command += argv[3];
    command += " '";
    command += argv[2];
    command += "' -o ";
    command += argv[4];
    int rc = system(command.c_str());
    std::vector<uint8_t> license = read_file(argv[4]);
    fprintf(stderr, "curl rc=%d license=%zu bytes\n", rc, license.size());
    if (license.empty()) {
        cdm->close();
        return 1;
    }
    if (cdm->update_session(sid, license.data(), static_cast<uint32_t>(license.size()), err,
                            sizeof(err)) != 0) {
        fprintf(stderr, "update_session failed: %s\n", err);
        cdm->close();
        return 1;
    }
    fprintf(stderr, "license accepted, keys=%d usable=%d\n", ctx.keys, ctx.usable);
    cdm->close();
    return ctx.usable > 0 ? 0 : 1;
}
