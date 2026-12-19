// port/sdk/d3d/deferred_ao_raw.hlsl: pass 1 (half resolution, compute) of the opt-in Ambient Occlusion setting.
//
// Horizon-based ambient occlusion (GTAO: Jimenez et al., "Practical Real-Time Strategies for Accurate Indirect
// Occlusion") from the scene depth alone. The surface normal is rebuilt from depth, not read from the game's bumped
// normal buffer, so a flat normal-mapped wall is a flat wall here and stays unshaded. Writes
// float4(visibility, 1, view distance, valid) into a half-resolution R16G16B16A16_SFLOAT image; pass 2
// (deferred_ao_shadow.hlsl) upsamples it against the full-resolution depth and multiplies the lighting by it.
//
// Halo 3's lightmaps already hold the large-scale occlusion of the level, so this pass only looks for nearby
// occluders (k_world_radius) and stays moderate: it adds the contact shading the lightmaps and the per-object
// shadows are too coarse for (where objects meet the ground, wall corners, crevices).
//
// Rebuild deferred_ao_shadow_spirv.h / deferred_ao_shadow_dxil.h with port/tools/helper_shaders.py.

#include "helper_binding.hlsli"

XE_VK([[vk::binding(0, 0)]]) Texture2D<float> scene_depth : register(t0);
XE_VK([[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]]) RWTexture2D<float4> ao_out : register(u0);
XE_VK([[vk::binding(2, 0)]]) cbuffer AoShadowParams : register(b0)
{
    float4 window_guest;       // the player's window in guest pixels: x0, y0, x1, y1
    float4 window_host;        // the same window in pixels of the depth image, inclusive: x0, y0, x1, y1
    float4 reserved0;
    float4 proj_params;        // x: m[0][0], y: m[1][1], z: m[2][0], w: m[2][1]
    float4 proj_z_depth;       // x: m[2][2], y: m[3][2], z: depth.i (-1/m32), w: depth.j (m22*depth.i)
    float4 viewport_transform; // guest pixel -> NDC: x: 2/vw, y: -2/vh, z: -2*x0/vw - 1, w: 2*y0/vh + 1
    float4 reserved1;
    float4 mode_params;        // x: ao_mode (1 medium, 2 high), y: unused, z: guest window width, w: guest window height
    float4 scale_tile;         // x: guest pixels per host pixel, y: host per guest, z, w: tile offset (0: one tile)
    float4 target_bounds;      // x: depth image width - 1, y: height - 1, z: half width, w: half height
};

static const float k_pi = 3.14159265f;
static const float k_half_pi = 1.57079633f;

// World units: 1 is about 3 m. Occluders further than this from a surface point do not shade it.
static const float k_world_radius = 0.35f;
// The search never reaches further than this share of the window's height, whatever the distance.
static const float k_max_radius_window = 0.16f;
// The first-person weapon and arms are in the depth image too, drawn with their own near plane: under the scene's
// projection they read as closer than anything the camera can get to. Nothing that close shades or is shaded.
static const float k_first_person_near = 0.16f;
static const float k_first_person_far = 0.26f;

float ign(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

float linearize_view_z(float z_ndc)
{
    const float denom = z_ndc * proj_z_depth.z + proj_z_depth.w;
    return (abs(denom) > 1e-7f) ? (1.0f / denom) : -1e5f;
}

// The view-space position of the centre of host pixel `px` at depth `z_ndc` (view space looks down -z).
float3 view_position(int2 px, float z_ndc)
{
    const float z_view = linearize_view_z(z_ndc);
    const float2 guest_px = (float2(px) + 0.5f) * scale_tile.x + scale_tile.zw;
    const float2 ndc = guest_px * viewport_transform.xy + viewport_transform.zw;
    return float3(-(ndc.x + proj_params.z) * z_view / proj_params.x, -(ndc.y + proj_params.w) * z_view / proj_params.y,
                  z_view);
}

// The geometric normal from the four neighbours' depths, taking on each axis the neighbour nearer in depth so the
// normal does not bend across a silhouette. Scale-free: a surface a hand's width from the camera has neighbours a
// fraction of a millimetre apart, and an absolute "too small to trust" test would throw its normal away.
float3 geometric_normal(int2 px, float3 P, float3 V, int2 lo, int2 hi)
{
    const int2 px_l = int2(max(px.x - 1, lo.x), px.y);
    const int2 px_r = int2(min(px.x + 1, hi.x), px.y);
    const int2 px_u = int2(px.x, max(px.y - 1, lo.y));
    const int2 px_d = int2(px.x, min(px.y + 1, hi.y));
    const float3 Pl = view_position(px_l, max(scene_depth.Load(int3(px_l, 0)), 1e-6f));
    const float3 Pr = view_position(px_r, max(scene_depth.Load(int3(px_r, 0)), 1e-6f));
    const float3 Pu = view_position(px_u, max(scene_depth.Load(int3(px_u, 0)), 1e-6f));
    const float3 Pd = view_position(px_d, max(scene_depth.Load(int3(px_d, 0)), 1e-6f));
    const float3 dx = (abs(Pl.z - P.z) < abs(Pr.z - P.z)) ? (P - Pl) : (Pr - P);
    const float3 dy = (abs(Pu.z - P.z) < abs(Pd.z - P.z)) ? (P - Pu) : (Pd - P);
    float3 N = cross(dx, dy);
    const float len2 = dot(N, N);
    if (!(len2 > dot(dx, dx) * dot(dy, dy) * 1e-8f))
        return V;
    N *= rsqrt(len2);
    return (dot(N, V) < 0.0f) ? -N : N;
}

// The cosine-weighted visible share of one slice between horizon angles h1 <= n <= h2, for a normal at angle n.
float integrate_arc(float h1, float h2, float n)
{
    const float cos_n = cos(n);
    const float sin_n = sin(n);
    return 0.25f * ((-cos(2.0f * h1 - n) + cos_n + 2.0f * h1 * sin_n) + (-cos(2.0f * h2 - n) + cos_n + 2.0f * h2 * sin_n));
}

// The highest horizon cosine along one side of a slice. `start` is the unoccluded (tangent plane) horizon.
float march_horizon(int2 centre, float2 direction, float radius_px, float noise, float3 P, float3 V, float start,
                    float radius, int2 lo, int2 hi)
{
    static const uint k_steps = 4u;
    float horizon = start;
    for (uint st = 0u; st < k_steps; ++st)
    {
        const float f = ((float)st + 0.2f + 0.8f * noise) / (float)k_steps;
        const int2 sp = int2(floor(float2(centre) + 0.5f + direction * max(f * f * radius_px, 1.5f)));
        if (sp.x < lo.x || sp.x > hi.x || sp.y < lo.y || sp.y > hi.y)
            break;
        const float sz = scene_depth.Load(int3(sp, 0));
        if (sz <= 1e-5f)
            continue; // sky
        const float3 S = view_position(sp, sz);
        if (-S.z < k_first_person_far)
            continue; // the weapon in hand
        const float3 d = S - P;
        const float len2 = dot(d, d);
        if (len2 >= radius * radius || len2 <= 0.0f)
            continue;
        const float len = sqrt(len2);
        // full weight over the inner 40% of the radius, none at its edge
        const float weight = saturate((radius - len) / (0.6f * radius));
        horizon = max(horizon, lerp(start, dot(d, V) / len, weight));
    }
    return horizon;
}

[RootSignature(XE_HELPER_ROOT_SIGNATURE)]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= (uint)target_bounds.z || tid.y >= (uint)target_bounds.w)
        return;
    const int2 lo = int2(window_host.xy);
    const int2 hi = int2(window_host.zw);
    const int2 px = int2(tid.xy * 2u);
    if (px.x < lo.x || px.x > hi.x || px.y < lo.y || px.y > hi.y)
    {
        ao_out[tid.xy] = float4(1.0f, 1.0f, 1e5f, 0.0f);
        return;
    }
    const float z_ndc = scene_depth.Load(int3(px, 0));
    if (z_ndc <= 1e-5f || abs(z_ndc * proj_z_depth.z + proj_z_depth.w) <= 1e-7f)
    {
        ao_out[tid.xy] = float4(1.0f, 1.0f, 1e5f, 0.0f); // sky
        return;
    }
    const float3 P = view_position(px, z_ndc);
    const float view_dist = max(-P.z, 0.0f);

    // host pixels a world unit covers at this depth; the search is capped at a share of the window's height, which
    // also shortens the world radius it stands for (so the falloff still reaches zero at the edge of the search)
    const float window_height = mode_params.w * scale_tile.y;
    const float pixels_per_unit = abs(proj_params.y) * 0.5f * window_height / max(view_dist, 0.05f);
    const float max_radius_px = k_max_radius_window * window_height;
    float radius = k_world_radius;
    float radius_px = radius * pixels_per_unit;
    if (radius_px > max_radius_px)
    {
        radius_px = max_radius_px;
        radius = radius_px / pixels_per_unit;
    }
    // too far for the search to cover more than a few pixels: nothing to find, fade out
    const float weight = smoothstep(k_first_person_near, k_first_person_far, view_dist) * saturate((radius_px - 3.0f) / 5.0f);
    if (weight <= 0.001f)
    {
        ao_out[tid.xy] = float4(1.0f, 1.0f, view_dist, 1.0f);
        return;
    }

    const float3 V = normalize(-P);
    const float3 N = geometric_normal(px, P, V, lo, hi);
    const float noise_direction = ign(float2(tid.xy));
    const float noise_step = ign(float2(tid.xy) + float2(7.31f, 13.73f));
    // a few degrees above the tangent plane: depth is stored per pixel, so a flat surface is a staircase of samples
    static const float k_horizon_bias = 0.07f;
    static const uint k_slices = 6u;

    float visibility = 0.0f;
    for (uint s = 0u; s < k_slices; ++s)
    {
        float sin_phi, cos_phi;
        sincos(((float)s + noise_direction) * (k_pi / (float)k_slices), sin_phi, cos_phi);
        const float2 omega = float2(cos_phi, sin_phi);
        // the slice's direction in view space: one host pixel along omega at P's depth, made perpendicular to V
        const float2 ndc_step = omega * (scale_tile.x * viewport_transform.xy);
        float3 T = float3(-ndc_step.x * P.z / proj_params.x, -ndc_step.y * P.z / proj_params.y, 0.0f);
        T -= V * dot(T, V);
        const float t_len2 = dot(T, T);
        if (!(t_len2 > 0.0f))
        {
            visibility += 1.0f;
            continue;
        }
        T *= rsqrt(t_len2);
        const float n_v = dot(N, V);
        const float n_t = dot(N, T);
        const float n_len = sqrt(n_v * n_v + n_t * n_t);
        if (n_len <= 1e-4f)
        {
            visibility += 1.0f;
            continue;
        }
        const float n = atan2(n_t, max(n_v, 1e-4f));
        const float start_pos = cos(min(n + k_half_pi - k_horizon_bias, k_pi));
        const float start_neg = cos(min(k_half_pi - n - k_horizon_bias, k_pi));
        const float cos_pos = march_horizon(px, omega, radius_px, noise_step, P, V, start_pos, radius, lo, hi);
        const float cos_neg = march_horizon(px, -omega, radius_px, noise_step, P, V, start_neg, radius, lo, hi);
        // an untouched horizon is the tangent plane itself (the bias taken back out): a flat surface is exactly 1
        float h2 = (cos_pos <= start_pos + 1e-4f) ? (n + k_half_pi) : acos(clamp(cos_pos, -1.0f, 1.0f));
        float h1 = (cos_neg <= start_neg + 1e-4f) ? (n - k_half_pi) : -acos(clamp(cos_neg, -1.0f, 1.0f));
        h1 = n + max(h1 - n, -k_half_pi);
        h2 = n + min(h2 - n, k_half_pi);
        visibility += n_len * integrate_arc(h1, h2, n);
    }
    visibility = saturate(visibility / (float)k_slices);

    // Medium and High trace the same thing; High only shades more deeply.
    const bool high = mode_params.x > 1.5f;
    const float ao = lerp(1.0f, max(visibility, high ? 0.35f : 0.50f), (high ? 1.0f : 0.6f) * weight);
    ao_out[tid.xy] = float4(ao, 1.0f, view_dist, 1.0f);
}
