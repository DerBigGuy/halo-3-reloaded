#ifndef HALO3_MANAGED_SHADER_ABI_H
#define HALO3_MANAGED_SHADER_ABI_H

#include "xenos_spirv_abi.h"

// Private startup handshake with the bundled launcher. Never retry an ordinary
// crash, a custom pack or a second request in the same launch.
#define H3_REQUEST_ABI6 86
#define H3_REQUEST_ABI5 87

static inline int h3_shader_retry(int code, int managed_abi, int already_retried)
{
    if (!already_retried && code == H3_REQUEST_ABI6 && managed_abi == XE_ABI_VERSION)
        return XE_ABI_VERSION_BINDLESS;
    if (!already_retried && code == H3_REQUEST_ABI5 && managed_abi == XE_ABI_VERSION_BINDLESS)
        return XE_ABI_VERSION;
    return 0;
}

static inline int h3_legacy_layout_fits(unsigned samplers, unsigned images,
                                        unsigned uniforms, unsigned dynamic_uniforms, unsigned sets)
{
    return samplers >= 6u * XE_SAMPLER_VARIANT_STRIDE && images >= XE_BINDING_SAMPLER &&
           uniforms >= XE_BINDING_VERTEX_FETCH + 1u && dynamic_uniforms >= XE_BINDING_VERTEX_FETCH + 1u &&
           sets >= 2u;
}
#endif
