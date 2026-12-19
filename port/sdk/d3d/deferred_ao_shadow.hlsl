// port/sdk/d3d/deferred_ao_shadow.hlsl: pass 2 (full resolution) of the opt-in Ambient Occlusion setting.
//
// Upsamples pass 1's half-resolution visibility (deferred_ao_raw.hlsl; t1: visibility, 1, view distance, valid)
// against the full-resolution scene depth (t0) and multiplies the lighting already in the LDR and HDR accumulation
// targets by it. Each of the 5x5 half-resolution taps is weighted by how close it lies to the plane through this
// pixel (its depth and its depth slope), so the visibility neither bleeds across a silhouette nor breaks up on a
// surface seen at a shallow angle.
//
// Rebuild deferred_ao_shadow_spirv.h / deferred_ao_shadow_dxil.h with port/tools/helper_shaders.py.

#ifdef __spirv__
#define AO_VK(...) __VA_ARGS__
#else
#define AO_VK(...)
#endif

#define AO_SHADOW_ROOT_SIGNATURE \
    "RootFlags(0), " \
    "DescriptorTable(SRV(t0, numDescriptors = 2, flags = DESCRIPTORS_VOLATILE), visibility = SHADER_VISIBILITY_PIXEL), " \
    "CBV(b0, visibility = SHADER_VISIBILITY_PIXEL)"

AO_VK([[vk::binding(0, 0)]]) Texture2D<float> scene_depth : register(t0);
AO_VK([[vk::binding(1, 0)]]) Texture2D<float4> ao_raw : register(t1);
AO_VK([[vk::binding(2, 0)]]) cbuffer AoShadowParams : register(b0)
{
    float4 window_guest;
    float4 window_host;        // the player's window in pixels of the depth image, inclusive: x0, y0, x1, y1
    float4 reserved0;
    float4 proj_params;
    float4 proj_z_depth;       // z: depth.i (-1/m32), w: depth.j (m22*depth.i)
    float4 viewport_transform;
    float4 reserved1;
    float4 mode_params;
    float4 scale_tile;
    float4 target_bounds;      // x: depth image width - 1, y: height - 1, z: half width, w: half height
};

// The same two distances as pass 1: the first-person weapon reads as closer than this and is left alone.
static const float k_first_person_near = 0.16f;
static const float k_first_person_far = 0.26f;

[RootSignature(AO_SHADOW_ROOT_SIGNATURE)]
float4 vs_main(uint vertex_id : SV_VertexID) : SV_Position
{
    float2 pos = float2((vertex_id == 2u) ? 3.0f : -1.0f, (vertex_id == 1u) ? 3.0f : -1.0f);
    return float4(pos, 0.0f, 1.0f);
}

struct PsOut
{
    float4 ldr : SV_Target0;
    float4 hdr : SV_Target1;
};

// View distance of a host pixel; negative for the sky.
float view_distance(int2 px)
{
    const float z_ndc = scene_depth.Load(int3(px, 0));
    const float denom = z_ndc * proj_z_depth.z + proj_z_depth.w;
    return (z_ndc <= 1e-5f || abs(denom) <= 1e-7f) ? -1.0f : max(-1.0f / denom, 0.0f);
}

PsOut plain(float v)
{
    PsOut o;
    o.ldr = float4(v, v, v, 1.0f);
    o.hdr = float4(v, v, v, 1.0f);
    return o;
}

[RootSignature(AO_SHADOW_ROOT_SIGNATURE)]
PsOut ps_main(float4 sv_pos : SV_Position)
{
    const int2 lo = int2(window_host.xy);
    const int2 hi = int2(window_host.zw);
    const int2 px = int2(sv_pos.xy);
    if (px.x < lo.x || px.x > hi.x || px.y < lo.y || px.y > hi.y)
        return plain(1.0f);
    const float view_dist = view_distance(px);
    const float near_fade = smoothstep(k_first_person_near, k_first_person_far, view_dist);
    if (near_fade <= 0.001f)
        return plain(1.0f); // sky, or the weapon in hand

    // The depth slope per host pixel, on each axis from the neighbour nearer in depth (as pass 1's normal).
    const float dl = view_distance(int2(max(px.x - 1, lo.x), px.y));
    const float dr = view_distance(int2(min(px.x + 1, hi.x), px.y));
    const float du = view_distance(int2(px.x, max(px.y - 1, lo.y)));
    const float dd = view_distance(int2(px.x, min(px.y + 1, hi.y)));
    float2 slope = float2((abs(dl - view_dist) < abs(dr - view_dist)) ? (view_dist - dl) : (dr - view_dist),
                          (abs(du - view_dist) < abs(dd - view_dist)) ? (view_dist - du) : (dd - view_dist));
    // a slope steeper than this is a silhouette on both sides, not a surface
    const float max_slope = view_dist * 0.05f;
    slope = clamp(slope, -max_slope, max_slope);
    const float inv_tolerance = 1.0f / (view_dist * 0.006f + 0.5f * (abs(slope.x) + abs(slope.y)) + 1e-4f);

    const int2 half_lo = (lo + 1) / 2;
    const int2 half_hi = min(hi / 2, int2((int)target_bounds.z - 1, (int)target_bounds.w - 1));
    const int2 base_half = px / 2;

    float sum = 0.0f;
    float weight_sum = 0.0f;
    float nearest = 1.0f;
    float nearest_error = 1e30f;
    [unroll]
    for (int ty = -2; ty <= 2; ++ty)
    {
        [unroll]
        for (int tx = -2; tx <= 2; ++tx)
        {
            const int2 tap = base_half + int2(tx, ty);
            if (tap.x < half_lo.x || tap.x > half_hi.x || tap.y < half_lo.y || tap.y > half_hi.y)
                continue;
            const float4 s = ao_raw.Load(int3(tap, 0));
            if (s.w < 0.5f)
                continue;
            // half-resolution texel `tap` was traced at host pixel 2 * tap
            const float2 offset = float2(tap * 2 - px);
            const float error = abs(s.z - (view_dist + dot(slope, offset))) * inv_tolerance;
            const float w = exp(-dot(offset, offset) * (1.0f / 18.0f)) * exp(-error * error);
            sum += s.x * w;
            weight_sum += w;
            if (error < nearest_error)
            {
                nearest_error = error;
                nearest = s.x;
            }
        }
    }
    // no tap on this pixel's surface (a thin object): take the one closest to it in depth, if it is close at all
    const float visibility = (weight_sum > 1e-3f) ? (sum / weight_sum) : ((nearest_error < 8.0f) ? nearest : 1.0f);
    return plain(lerp(1.0f, saturate(visibility), near_fade));
}
