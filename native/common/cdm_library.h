/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SLIMVINE_CDM_LIBRARY_H
#define SLIMVINE_CDM_LIBRARY_H

#include <atomic>
#include <string>

#include "cdm_abi.h"

namespace slimvine {

struct LibrarySlot {
    const char *path;
    const char *init_symbol;
    int max_interface;
    void *handle = nullptr;
    bool tried = false;
    SlimvineCdmInitFn initialize = nullptr;
    SlimvineCdmCreateFn create = nullptr;
    SlimvineCdmVersionFn version = nullptr;
    std::atomic<int> fit{0}; /* 0 untried, 1 usable, 2 failed */

    LibrarySlot(const char *library_path, const char *init_name, int interface_version)
        : path(library_path), init_symbol(init_name), max_interface(interface_version) {}

    bool usable() const;
    void mark_failed();
    void mark_ready();
    bool load(std::string &error);
};

} // namespace slimvine

#endif /* SLIMVINE_CDM_LIBRARY_H */
