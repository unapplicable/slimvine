/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cdm_library.h"

#include <dlfcn.h>
#include <unistd.h>

#include <mutex>

#include "log.h"

namespace slimvine {

namespace {
std::mutex g_library_mutex;
}

bool LibrarySlot::usable() const {
    return fit.load() != 2 && access(path, R_OK) == 0;
}

void LibrarySlot::mark_failed() {
    int expected = 0;
    if (fit.compare_exchange_strong(expected, 2)) {
        slimvine_log("[cdm] %s unavailable in this process", path);
    }
}

void LibrarySlot::mark_ready() {
    fit.store(1);
}

bool LibrarySlot::load(std::string &error) {
    std::lock_guard<std::mutex> guard(g_library_mutex);
    if (handle) {
        return true;
    }
    if (tried) {
        error = "module not loadable";
        return false;
    }
    tried = true;
    void *opened = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!opened) {
        const char *why = dlerror();
        error = why ? why : "dlopen failed";
        slimvine_log("[cdm] %s: %s", path, error.c_str());
        return false;
    }
    initialize = reinterpret_cast<SlimvineCdmInitFn>(dlsym(opened, init_symbol));
    create = reinterpret_cast<SlimvineCdmCreateFn>(dlsym(opened, "CreateCdmInstance"));
    version = reinterpret_cast<SlimvineCdmVersionFn>(dlsym(opened, "GetCdmVersion"));
    if (!initialize || !create) {
        error = "entry points missing";
        slimvine_log("[cdm] %s: %s", path, error.c_str());
        return false;
    }
    initialize();
    handle = opened;
    slimvine_log("[cdm] %s loaded (version %s)", path, version ? version() : "unknown");
    return true;
}

} // namespace slimvine
