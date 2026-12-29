/* SPDX-License-Identifier: GPL-3.0-or-later
 * bisolated probe for the slimvine WebOS-ATL DRM provider plugin.
 * Usage: slimvine-probe <path/to/libslimvine.so>
 * Exit 0 only when the provider loads, supports the ATL ABI and reports a usable Widevine CDM.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include "atl_drm_provider.h"

typedef const atl_drm_provider *(*get_fn)(uint32_t);

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: slimvine-probe <libslimvine.so>\n");
        return 2;
    }
    dlerror();
    void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "slimvine-probe: %s\n", dlerror());
        return 1;
    }
    void *sym = dlsym(h, "atl_drm_provider_get");
    if (!sym) {
        fprintf(stderr, "slimvine-probe: missing atl_drm_provider_get\n");
        return 1;
    }
    get_fn get = NULL;
    memcpy(&get, &sym, sizeof(get));
    const atl_drm_provider *p = get(ATL_DRM_ABI_VERSION);
    if (!p || p->abi_version != ATL_DRM_ABI_VERSION || !p->probe_fn) {
        fprintf(stderr, "slimvine-probe: provider ABI mismatch\n");
        return 1;
    }
    atl_drm_caps caps;
    memset(&caps, 0, sizeof(caps));
    caps.struct_size = sizeof(caps);
    caps.abi_version = ATL_DRM_ABI_VERSION;
    int rc = p->probe_fn("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed", &caps);
    if (rc != 0) {
        fprintf(stderr, "slimvine-probe: Widevine CDM not available (rc=%d)\n", rc);
        return 1;
    }
    printf("provider=%s level=%s max=%d drm=%s svp=%d\n", caps.provider, caps.security_level,
           caps.max_security_level, caps.drm_type, caps.svp_version);
    return caps.max_security_level > 0 ? 0 : 1;
}
