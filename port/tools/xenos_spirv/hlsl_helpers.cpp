// HLSL backend: the declarations every module shares (the D3D12 binding of xenos.h, hlsl_text.h) and the fixed host
// modules the D3D12 device pairs with translated shaders, the HLSL forms of helpers.cpp (tessellation VS / HS,
// rectangle-list GS) plus the point-sprite GS D3D12 needs (Vulkan rasterizes sprites itself) and the root signature
// alone. Every text is a heap string the caller frees.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "hlsl.h"
#include "hlsl_text.h"

namespace xenos {

// The root signature alone: dxc -T rootsig_1_1 -E XE_ROOT_SIGNATURE.
Str hlsl_root_signature() {
    return str_clone(S("// the D3D12 root signature of every translated module (xenos.h XENOS_D3D12_ROOT_SIGNATURE)\n"
                       "#define XE_ROOT_SIGNATURE \"" XENOS_D3D12_ROOT_SIGNATURE "\"\n"));
}

// The adaptive tessellation vertex shader (as helper_tess_vs): the "index" is a factor's bits (SV_VertexID is the
// index buffer's value), byte-swapped by XeSystem.tessellation.z, + 1, clamped to tessellation.xy.
Str hlsl_helper_tess_vs() { return str_clone(S(HLSL_PRELUDE HLSL_TESS_TYPES HLSL_TESS_VS_MAIN)); }

// The adaptive tessellation hull shader (as helper_tess_tcs): guest edge 0 is v0 -> v1, 1 v1 -> v2, 2 v2 -> v0;
// SV_TessFactor 0 is the U0 edge (v1 -> v2), 1 the V0 edge (v2 -> v0), 2 the W0 edge (v0 -> v1) as in Vulkan; the
// inside factor is the least of the edges.
Str hlsl_helper_tess_hs() { return str_clone(S(HLSL_PRELUDE HLSL_TESS_TYPES HLSL_TESS_HS_MAIN)); }

// The rectangle-list geometry shader for vertex shaders writing `locations` (as helper_rect_gs): the longest edge
// picks the strip order, the fourth vertex is v1 - v0 + v2 for the position, the clip distances and every
// interpolator of the set (the others stay zero).
bool hlsl_helper_rect_gs(u32 locations, Str *text, Str *err) {
    *text = {};
    *err = {};
    Buf sb = {};
    sb.str(HLSL_PRELUDE);
    sb.str(HLSL_INTERFACE);
    sb_fmt(&sb, "// interpolators: 0x%08X\n", locations);
    sb.str("[RootSignature(XE_ROOT_SIGNATURE)]\n[maxvertexcount(4)]\nvoid main(triangle XeInterface xe_v[3], inout TriangleStream<XeInterface> xe_stream) {\n");
    // squared edge lengths: [0] 12, [1] 20, [2] 01
    for (int k = 0; k < 3; k++) {
        sb_fmt(&sb, "\tfloat4 e%d_p0 = xe_v[%d].position;\n\tfloat4 e%d_p1 = xe_v[%d].position;\n", k, (1 + k) % 3, k, (2 + k) % 3);
        sb_fmt(&sb, "\tfloat e%d_dx = e%d_p1.x - e%d_p0.x;\n\tfloat e%d_dy = e%d_p1.y - e%d_p0.y;\n", k, k, k, k, k, k);
        sb_fmt(&sb, "\tfloat edge%d = (e%d_dx * e%d_dx) + (e%d_dy * e%d_dy);\n", k, k, k, k, k);
    }
    sb.str("\tint first = ((edge0 > edge1) && (edge0 > edge2)) ? 0 : ((edge1 > edge2) ? 1 : 2);\n");
    sb.str("\tint vi0 = first;\n");
    for (int k = 1; k < 3; k++) sb_fmt(&sb, "\tint n%d = first + %d;\n\tint vi%d = (n%d < 3) ? n%d : (n%d - 3);\n", k, k, k, k, k, k);
    sb.str("\tXeInterface o;\n");
    for (int k = 0; k < 3; k++) {
        sb.str("\to = (XeInterface)0;\n");
        for (u32 l = 0; l < 32; l++) {
            if ((locations & (1u << l)) == 0) continue;
            if (l >= HLSL_INTERFACE_SLOTS) {
                sb.b.free_all();
                *err = afmt("D3D12 interface: location %d has no slot", l);
                return false;
            }
            sb_fmt(&sb, "\to.l%d = xe_v[vi%d].l%d;\n", l, k, l);
        }
        sb_fmt(&sb, "\to.position = xe_v[vi%d].position;\n", k);
        sb_fmt(&sb, "\to.clip_distance_0 = xe_v[vi%d].clip_distance_0;\n\to.clip_distance_1 = xe_v[vi%d].clip_distance_1;\n", k, k);
        sb.str("\txe_stream.Append(o);\n");
    }
    // c - a + d (v1 - v0 + v2)
    sb.str("\to = (XeInterface)0;\n");
    for (u32 l = 0; l < 32; l++) {
        if ((locations & (1u << l)) == 0) continue;
        sb_fmt(&sb, "\to.l%d = (xe_v[vi1].l%d - xe_v[vi0].l%d) + xe_v[vi2].l%d;\n", l, l, l, l);
    }
    sb.str("\to.position = (xe_v[vi1].position - xe_v[vi0].position) + xe_v[vi2].position;\n");
    sb.str("\to.clip_distance_0 = (xe_v[vi1].clip_distance_0 - xe_v[vi0].clip_distance_0) + xe_v[vi2].clip_distance_0;\n");
    sb.str("\to.clip_distance_1 = (xe_v[vi1].clip_distance_1 - xe_v[vi0].clip_distance_1) + xe_v[vi2].clip_distance_1;\n");
    sb.str("\txe_stream.Append(o);\n\txe_stream.RestartStrip();\n}\n");
    *text = sb.view();
    return true;
}

// The point-sprite geometry shader (D3D12 only; Vulkan rasterizes PointSize itself): a square of XEPSIZE host pixels
// around the point (XeSystem.point.zw: guest pixel -> NDC, 2 / the guest viewport size; pixel_scale: guest pixels per
// host pixel), XESPRITETEXCOORD s left to right and t top to bottom as gl_PointCoord, every interpolator, and the
// clip distances of the point (a point clipped by a plane is dropped whole, as Vulkan clips points).
Str hlsl_helper_point_gs() { return str_clone(S(HLSL_PRELUDE HLSL_INTERFACE HLSL_POINT_GS_MAIN)); }

} // namespace xenos
