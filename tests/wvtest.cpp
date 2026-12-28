// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone webOS Widevine v8 CDM smoke test: session -> license request -> license update.
#include "cdm.h"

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

static void on_message(void *u, const char *sid, int type, const uint8_t *msg, uint32_t len) {
    Ctx *c = (Ctx *) u;
    c->message.assign(msg, msg + len);
    c->message_type = type;
    if (!c->sid.empty()) fprintf(stderr, "message sid=%s type=%d len=%u\n", sid, type, len);
    else c->sid = sid;
}
static void on_keys(void *u, const char *sid, const cdm_key *keys, int n) {
    Ctx *c = (Ctx *) u;
    c->keys++;
    for (int i = 0; i < n; i++) {
        char id[80] = "";
        for (uint32_t j = 0; j < keys[i].len && j < 32; j++)
            snprintf(id + j * 2, sizeof(id) - j * 2, "%02x", keys[i].id[j]);
        fprintf(stderr, "key sid=%s id=%s status=%d\n", sid, id, keys[i].status);
        if (keys[i].status == CDM_KEY_USABLE) c->usable++;
    }
}
static void on_closed(void *u, const char *sid) { fprintf(stderr, "closed sid=%s\n", sid); }

static std::vector<uint8_t> read_file(const char *path) {
    std::vector<uint8_t> out;
    FILE *f = fopen(path, "rb");
    if (!f) return out;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0) {
        out.resize((size_t) n);
        if (fread(out.data(), 1, out.size(), f) != out.size()) out.clear();
    }
    fclose(f);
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
    if (init.empty()) { fprintf(stderr, "missing PSSH %s\n", argv[1]); return 2; }
    const char *dir = getenv("SLIMVINE_CDM_DIR");
    if (!dir) dir = "/tmp/slimvine-cdm";
    mkdir(dir, 0777);
    chmod(dir, 0777);

    Ctx ctx;
    cdm_events ev = {on_message, on_keys, on_closed};
    char err[256] = "";
    fprintf(stderr, "supported=%d\n", cdm_supported("com.widevine.alpha"));
    tvf_cdm *c = cdm_open("com.widevine.alpha", &ev, &ctx, err, sizeof(err));
    if (!c) { fprintf(stderr, "cdm_open failed: %s\n", err); return 1; }
    fprintf(stderr, "opened, svpVersion=%d\n", cdm_svp_version("com.widevine.alpha"));
    char sid[256] = "";
    if (cdm_create_session(c, 0, "cenc", init.data(), (uint32_t) init.size(), sid, sizeof(sid), err, sizeof(err)) != 0) {
        fprintf(stderr, "create_session failed: %s\n", err);
        cdm_close(c);
        return 1;
    }
    fprintf(stderr, "session=%s\n", sid);
    if (ctx.message.empty()) {
        fprintf(stderr, "no license request message\n");
        cdm_close(c);
        return 1;
    }
    FILE *req = fopen(argv[3], "wb");
    if (!req || fwrite(ctx.message.data(), 1, ctx.message.size(), req) != ctx.message.size()) {
        fprintf(stderr, "write request failed\n");
        return 1;
    }
    fclose(req);
    fprintf(stderr, "request=%zu bytes (type %d)\n", ctx.message.size(), ctx.message_type);

    std::string cmd = "curl -k -sS --max-time 30 -X POST -H 'Content-Type: application/octet-stream' --data-binary @";
    cmd += argv[3];
    cmd += " '";
    cmd += argv[2];
    cmd += "' -o ";
    cmd += argv[4];
    int rc = system(cmd.c_str());
    std::vector<uint8_t> lic = read_file(argv[4]);
    fprintf(stderr, "curl rc=%d license=%zu bytes\n", rc, lic.size());
    if (lic.empty()) { cdm_close(c); return 1; }
    if (cdm_update_session(c, sid, lic.data(), (uint32_t) lic.size(), err, sizeof(err)) != 0) {
        fprintf(stderr, "update_session failed: %s\n", err);
        cdm_close(c);
        return 1;
    }
    fprintf(stderr, "license accepted, keys=%d usable=%d\n", ctx.keys, ctx.usable);
    cdm_close(c);
    return ctx.usable > 0 ? 0 : 1;
}
