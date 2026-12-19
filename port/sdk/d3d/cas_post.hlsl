// port/sdk/d3d/cas_post.hlsl: the opt-in Image Sharpening setting (contrast-adaptive sharpening: AMD FidelityFX CAS).
//
// Runs on the finished 3D picture, after Halo 3's own post-processing and the Anti-Aliasing setting and before the HUD,
// menus and text are drawn, so only the scene is sharpened. Sharpening is judged on roughly what the eye sees: the
// square root of the colour as a share of display white. Halo 3's display target holds linear light times
// 2^its exponent bias (params.y undoes that); a pixel brighter than white is left as it is.
// Every fetch stays inside rect, so one split-screen player's picture never sharpens against another's.
//
// Rebuild cas_post_spirv.h / cas_post_dxil.h with port/tools/helper_shaders.py.

#include "helper_binding.hlsli"

#ifdef CAS_DST_U8
#define CAS_DST_FORMAT "rgba8"
#else
#define CAS_DST_FORMAT "rgba16f"
#endif

XE_VK([[vk::binding(0, 0)]]) Texture2D<float4> source : register(t0);
XE_VK([[vk::binding(1, 0)]] [[vk::image_format(CAS_DST_FORMAT)]]) RWTexture2D<float4> destination : register(u0);
XE_VK([[vk::binding(2, 0)]]) cbuffer parameters : register(b0)
{
    int4 rect;      // x0, y0, width, height
    float4 params;  // x: sharpness 0..1; y: 1 / display white for a linear-light target, 0 for a display-encoded one;
                    // z: display white
};

int2 clamp_rect(int2 p, int4 r)
{
    return clamp(p, r.xy, r.xy + r.zw - int2(1, 1));
}

float3 encode_color(float3 c)
{
    return (params.y > 0.0f) ? sqrt(max(c, 0.0f) * params.y) : saturate(c);
}

float3 decode_color(float3 p)
{
    return (params.y > 0.0f) ? p * p * params.z : saturate(p);
}

float4 fetch_clamped(int2 p)
{
    return source.Load(int3(clamp_rect(p, rect), 0));
}

[RootSignature(XE_HELPER_ROOT_SIGNATURE)]
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)rect.z || id.y >= (uint)rect.w)
        return;

    const int2 at = rect.xy + int2(id.xy);
    const float4 rgbaE = fetch_clamped(at);
    const float sharpness = saturate(params.x);
    if (sharpness <= 1e-4f)
    {
        destination[at] = rgbaE;
        return;
    }

    // 3x3 neighborhood:
    //   a b c
    //   d e f
    //   g h i
    const float3 a = encode_color(fetch_clamped(at + int2(-1, -1)).rgb);
    const float3 b = encode_color(fetch_clamped(at + int2( 0, -1)).rgb);
    const float3 c = encode_color(fetch_clamped(at + int2( 1, -1)).rgb);
    const float3 d = encode_color(fetch_clamped(at + int2(-1,  0)).rgb);
    const float3 e = encode_color(rgbaE.rgb);
    const float3 f = encode_color(fetch_clamped(at + int2( 1,  0)).rgb);
    const float3 g = encode_color(fetch_clamped(at + int2(-1,  1)).rgb);
    const float3 h = encode_color(fetch_clamped(at + int2( 0,  1)).rgb);
    const float3 i = encode_color(fetch_clamped(at + int2( 1,  1)).rgb);

    // Soft min and max (5-tap cross + 9-tap full) to eliminate diagonal zippering.
    float3 mnRGB = min(min(min(d, e), min(f, b)), h);
    const float3 mnRGB2 = min(mnRGB, min(min(a, c), min(g, i)));
    mnRGB += mnRGB2;

    float3 mxRGB = max(max(max(d, e), max(f, b)), h);
    const float3 mxRGB2 = max(mxRGB, max(max(a, c), max(g, i)));
    mxRGB += mxRGB2;

    // Sharpen less where the neighbourhood is already near black or white, or already high in contrast; not at all
    // where it is brighter than white.
    const float3 rcpMRGB = rcp(max(mxRGB, float3(1e-5f, 1e-5f, 1e-5f)));
    const float3 ampRGB = sqrt(saturate(min(mnRGB, 2.0f - mxRGB) * rcpMRGB));

    // The weight of the four neighbours taken away: -1/14 at sharpness 0 to -1/5.4 at 1.
    const float3 wRGB = ampRGB * -rcp(lerp(14.0f, 5.4f, sharpness));
    const float3 outP = max(((b + d + f + h) * wRGB + e) * rcp(1.0f + 4.0f * wRGB), 0.0f);

    destination[at] = float4(decode_color(outP), rgbaE.a);
}
