/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SLIMVINE_PROVIDER_CORE_H
#define SLIMVINE_PROVIDER_CORE_H

#include <stdint.h>

#include "atl_drm_provider.h"
#include "cdm_runtime.h"

namespace slimvine {

struct ProviderDescriptor {
    const char *name;
    const char *uuid;
    const char *key_system;
    const char *vendor;
    const char *version;
    const char *description;
    const char *algorithms;
    const char *system_id;
    uint32_t priority;
    const ModuleBackend &(*backend)();
};

/* Defined by exactly one backend translation unit per provider shared object. */
const ProviderDescriptor &slimvine_provider_descriptor();

} // namespace slimvine

#endif /* SLIMVINE_PROVIDER_CORE_H */
