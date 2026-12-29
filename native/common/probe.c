/* SPDX-License-Identifier: GPL-3.0-or-later
 * Isolated probe for one slimvine WebOS-ATL DRM provider plugin.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include "atl_drm_provider.h"

#ifndef SLIMVINE_PROBE_UUID
#error "SLIMVINE_PROBE_UUID must be defined"
#endif
#ifndef SLIMVINE_PROBE_NAME
#define SLIMVINE_PROBE_NAME "slimvine"
#endif

typedef const atl_drm_provider *(*get_provider_fn)(uint32_t);

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <path/to/provider.so>\n", SLIMVINE_PROBE_NAME "-probe");
        return 2;
    }
    dlerror();
    void *handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char *why = dlerror();
        fprintf(stderr, "%s-probe: %s\n", SLIMVINE_PROBE_NAME, why ? why : "dlopen failed");
        return 1;
    }
    void *symbol = dlsym(handle, "atl_drm_provider_get");
    if (!symbol) {
        fprintf(stderr, "%s-probe: missing atl_drm_provider_get\n", SLIMVINE_PROBE_NAME);
        return 1;
    }
    get_provider_fn get_provider = NULL;
    memcpy(&get_provider, &symbol, sizeof(get_provider));
    const atl_drm_provider *provider = get_provider(ATL_DRM_ABI_VERSION);
    if (!provider || provider->abi_version != ATL_DRM_ABI_VERSION || !provider->probe_fn) {
        fprintf(stderr, "%s-probe: provider ABI mismatch\n", SLIMVINE_PROBE_NAME);
        return 1;
    }
    atl_drm_caps caps;
    memset(&caps, 0, sizeof(caps));
    caps.struct_size = sizeof(caps);
    caps.abi_version = ATL_DRM_ABI_VERSION;
    int rc = provider->probe_fn(SLIMVINE_PROBE_UUID, &caps);
    if (rc != 0) {
        fprintf(stderr, "%s-probe: CDM not available for %s (rc=%d)\n", SLIMVINE_PROBE_NAME,
                SLIMVINE_PROBE_UUID, rc);
        return 1;
    }
    printf("provider=%s level=%s max=%d drm=%s svp=%d\n", caps.provider,
           caps.security_level, caps.max_security_level, caps.drm_type,
           caps.svp_version);
    return caps.max_security_level > 0 ? 0 : 1;
}
