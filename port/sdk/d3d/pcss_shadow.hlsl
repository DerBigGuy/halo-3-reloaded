// port/sdk/d3d/pcss_shadow.hlsl: the Soft level of the opt-in Shadow Quality setting.
//
// Stands in for the pixel shader of Halo 3's per-object shadow pass (rasterizer\shaders\shadow_apply*, drawn by
// c_lightmap_shadows_view::submit_visibility_and_render) and changes one thing in it: how the shadow map is filtered.
// Halo 3 averages a fixed 3x3 or 4x4 block of shadow-map texels, so an edge is as soft as the map is coarse. Here the
// edge widens with the distance between the surface and what shades it (percentage-closer soft shadows: Fernando,
// "Percentage-Closer Soft Shadows"), as a real shadow's does: crisp where a wheel meets the ground, soft further out.
//
// Everything else follows Halo 3's shader, so a shadow is exactly as dark here as at the other levels: the strength
// falls with the surface's angle to the light and towards the far end of the shadow's box, the lit share is squared,
// and the atmosphere's inscattering is added back over the darkened pixel. The draw keeps the game's stencil test
// (the pixels inside the shadow's box) and blend ((1 - a) * rgb + a * destination, colour channels only), and never
// discards, so the stencil is cleared wherever the game's own shader would clear it.
//
// Rebuild pcss_shadow_spirv.h / pcss_shadow_dxil.h with port/tools/helper_shaders.py.

#ifdef __spirv__
#define PCSS_VK(...) __VA_ARGS__
#else
#define PCSS_VK(...)
#endif

#define PCSS_ROOT_SIGNATURE \
    "RootFlags(0), " \
    "DescriptorTable(SRV(t0, numDescriptors = 3, flags = DESCRIPTORS_VOLATILE), visibility = SHADER_VISIBILITY_PIXEL), " \
    "CBV(b0, visibility = SHADER_VISIBILITY_PIXEL), " \
    "StaticSampler(s0, filter = FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, " \
        "addressU = TEXTURE_ADDRESS_CLAMP, addressV = TEXTURE_ADDRESS_CLAMP, addressW = TEXTURE_ADDRESS_CLAMP, " \
        "comparisonFunc = COMPARISON_LESS_EQUAL, visibility = SHADER_VISIBILITY_PIXEL)"

PCSS_VK([[vk::binding(0, 0)]]) Texture2D<float> scene_depth : register(t0);
PCSS_VK([[vk::binding(1, 0)]]) Texture2D<float> shadow_depth : register(t1);
PCSS_VK([[vk::binding(2, 0)]]) Texture2D<float4> scene_normal : register(t2);
PCSS_VK([[vk::binding(3, 0)]]) SamplerComparisonState shadow_cmp_sampler : register(s0);
PCSS_VK([[vk::binding(4, 0)]]) cbuffer PcssParams : register(b0)
{
    float4 screen_to_shadow[3]; // the game's c1..c3: (ndc.x * z, ndc.y * z, z, 1) in view space -> shadow map u, v, depth
    float4 fog[2];              // the game's c4, c5: inscattering = fog[0] * view distance + fog[1]
    float4 viewport_transform;  // the game's c8: guest pixel -> NDC
    float4 depth_params;        // x, y: the game's c9.xy (scene depth -> 1 / view z); z: the used share of the map
    float4 light_dir_fade;      // xyz: the game's c10 (light direction, world); w: c11.x (this shadow's fade)
    float4 shadow_meta;         // x: world units a unit of shadow depth spans; y: world units across the used part of the map;
                                // z, w: what the host multiplies the LDR / HDR output by (2^the target's exponent bias)
    float4 exposure_scale;      // x, y: the game's c0.x and c0.x / c0.y (LDR, HDR colour scale); z, w: guest pixels per host pixel
    float4 target_info;         // x, y: the scene depth image's last pixel; z, w: the game's c0.w, c0.z (LDR, HDR alpha scale)
    float4 tile_offset;         // x, y: the game's c108.xy; z, w: the game's pixel bools 14, 15 (LDR, HDR colour as a square root)
};

// How fast an edge widens: world units of blur radius per world unit between the surface and what shades it. The sun's
// disc alone would give about 0.005; this is a wider light, enough to read as soft at the size of a player's shadow.
static const float k_penumbra_slope = 0.02f;
// No edge is blurred over more than k_max_penumbra or less than k_min_penumbra (world units; 1 is about 3 m), nor over
// less than k_min_texels map texels.
static const float k_max_penumbra = 0.035f;
static const float k_min_penumbra = 0.004f;
static const float k_min_texels = 1.0f;
// The most depth a tap is let off by for the surface's own slope across the filter (world units). It keeps an object's
// lit faces from shading themselves; held this small, a wheel still shades the ground right up to where it stands.
static const float k_max_slope_bias = 0.01f;
static const uint k_search_taps = 12u;
static const uint k_filter_taps = 16u;

[RootSignature(PCSS_ROOT_SIGNATURE)]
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

// Interleaved gradient noise (Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare").
float ign(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// Point `index` of `count` on a unit disc, evenly spread (Vogel's spiral), turned by `angle`.
float2 disc_point(uint index, uint count, float angle)
{
    float s, c;
    sincos((float)index * 2.39996323f + angle, s, c);
    return float2(c, s) * sqrt(((float)index + 0.5f) / (float)count);
}

// One bilinear tap: the lit share of the four texels around `uv` for a surface at depth `reference`. Done by hand: the
// map is not always an image the hardware can compare against (a colour copy of the depth, on Vulkan).
float lit_tap(float2 uv, float reference, float image_size, int last_texel)
{
    const float2 at_texel = uv * image_size - 0.5f;
    const float2 base = floor(at_texel);
    const float2 f = at_texel - base;
    const int2 i0 = clamp(int2(base), int2(0, 0), int2(last_texel, last_texel));
    const int2 i1 = min(i0 + 1, int2(last_texel, last_texel));
    const float4 lit = step(reference, float4(shadow_depth.Load(int3(i0, 0)), shadow_depth.Load(int3(i1.x, i0.y, 0)),
                                             shadow_depth.Load(int3(i0.x, i1.y, 0)), shadow_depth.Load(int3(i1, 0))));
    return lerp(lerp(lit.x, lit.y, f.x), lerp(lit.z, lit.w, f.x), f.y);
}

// The lit share of the light at shadow-map position `at` (u, v, depth): 1 fully lit, 0 fully shadowed. The map holds
// only the object, never the ground it shades, so the ground needs no bias of its own; the little there is serves the
// object's own faces.
float lit_share(float3 at, float n_dot_l, float2 pixel)
{
    uint map_width, map_height;
    shadow_depth.GetDimensions(map_width, map_height);
    const float image_size = (float)map_width;
    const float texel = 1.0f / image_size;
    const float used = depth_params.z;
    const float2 uv_lo = 0.5f * texel;
    const float2 uv_hi = max(used - 0.5f * texel, uv_lo);
    const int last_texel = max((int)(used * image_size) - 1, 0);
    const float units_per_depth = max(shadow_meta.x, 1e-3f);
    const float uv_per_unit = used / max(shadow_meta.y, 1e-3f);
    const float angle = ign(pixel) * 6.2831853f;
    // a surface turned from the light crosses more depth over the width of the filter
    const float slope = min(sqrt(saturate(1.0f - n_dot_l * n_dot_l)) / max(n_dot_l, 0.2f), 3.0f);

    // 1: how far towards the light is whatever shades this point? Look over the widest edge it could have here.
    const float below_top = at.z * units_per_depth;
    const float search = clamp(min(k_penumbra_slope * below_top, k_max_penumbra) * uv_per_unit, 2.0f * texel, 0.25f * used);
    float blocker_depth = 0.0f;
    float blockers = 0.0f;
    [unroll]
    for (uint i = 0u; i < k_search_taps; ++i)
    {
        const float2 uv = clamp(at.xy + disc_point(i, k_search_taps, angle) * search, uv_lo, uv_hi);
        const float d = shadow_depth.Load(int3(int2(uv * image_size), 0));
        if (d < at.z - 5e-5f)
        {
            blocker_depth += d;
            blockers += 1.0f;
        }
    }
    if (blockers < 0.5f)
        return 1.0f;

    // 2: the edge's width from that distance
    const float distance = max(at.z - blocker_depth / blockers, 0.0f) * units_per_depth;
    const float radius_world = clamp(k_penumbra_slope * distance, k_min_penumbra, k_max_penumbra);
    const float radius = clamp(radius_world * uv_per_unit, k_min_texels * texel, 0.25f * used);
    const float bias = min((radius / uv_per_unit) * slope, k_max_slope_bias) / units_per_depth + 5e-5f;

    // 3: the share of that disc the light reaches
    float lit = 0.0f;
    [unroll]
    for (uint j = 0u; j < k_filter_taps; ++j)
    {
        const float2 uv = clamp(at.xy + disc_point(j, k_filter_taps, angle + 1.0471975f) * radius, uv_lo, uv_hi);
        lit += lit_tap(uv, at.z - bias, image_size, last_texel);
    }
    return lit * (1.0f / (float)k_filter_taps);
}

[RootSignature(PCSS_ROOT_SIGNATURE)]
PsOut ps_main(float4 sv_pos : SV_Position)
{
    const int2 host_px = clamp(int2(sv_pos.xy), int2(0, 0), int2((int)target_info.x, (int)target_info.y));
    const float denom = scene_depth.Load(int3(host_px, 0)) * depth_params.x + depth_params.y;
    const float z_view = (abs(denom) > 1e-7f) ? (1.0f / denom) : -1e5f;
    // the game's VPOS: whole guest pixels
    const float2 guest_px = sv_pos.xy * exposure_scale.zw - 0.5f + tile_offset.xy;
    const float2 ndc = guest_px * viewport_transform.xy + viewport_transform.zw;
    const float4 view_ray = float4(ndc * z_view, z_view, 1.0f);
    const float3 at = float3(dot(screen_to_shadow[0], view_ray), dot(screen_to_shadow[1], view_ray),
                             dot(screen_to_shadow[2], view_ray));

    const float3 normal = scene_normal.Load(int3(host_px, 0)).rgb * 2.0f - 1.0f;
    const float n_dot_l = saturate(dot(normal, light_dir_fade.xyz));
    float far_end = saturate(2.0f * at.z - 1.0f);
    far_end *= far_end;
    const float strength = light_dir_fade.w * (1.0f - far_end * far_end) * n_dot_l;

    float shadow = 1.0f;
    if (strength > 0.001f)
    {
        shadow = saturate(lit_share(at, n_dot_l, sv_pos.xy) * strength + 1.01f - strength);
        shadow *= shadow;
    }

    const float3 inscatter = fog[0].rgb * -z_view + fog[1].rgb;
    float3 ldr = inscatter * exposure_scale.x;
    float3 hdr = inscatter * exposure_scale.y;
    if (tile_offset.z > 0.5f)
        ldr = sqrt(abs(ldr));
    if (tile_offset.w > 0.5f)
        hdr = sqrt(abs(hdr));
    PsOut o;
    o.ldr = float4(ldr, shadow * target_info.z) * shadow_meta.z;
    o.hdr = float4(hdr, shadow * target_info.w) * shadow_meta.w;
    return o;
}
