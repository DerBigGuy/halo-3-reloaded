// The fixed HLSL text the D3D12 modules share (hlsl_io.cpp: the translated modules; hlsl_helpers.cpp: the host modules).
#ifndef PORT_TOOLS_XENOS_SPIRV_HLSL_TEXT_H
#define PORT_TOOLS_XENOS_SPIRV_HLSL_TEXT_H

#define HLSL_PRELUDE \
    "#define XE_ROOT_SIGNATURE \"" XENOS_D3D12_ROOT_SIGNATURE "\"\n" \
    "\n" \
    "cbuffer XeSystem : register(b0, space0) {\n" \
    "\tfloat4 xe_ndc_scale;\n" \
    "\tfloat4 xe_ndc_offset;\n" \
    "\tfloat4 xe_pixel_scale;\n" \
    "\tuint4 xe_alpha_test;\n" \
    "\tfloat4 xe_color_exp_bias;\n" \
    "\tuint4 xe_memexport_ranges[4];\n" \
    "\tfloat4 xe_point;\n" \
    "\tuint4 xe_vertex;\n" \
    "\tfloat4 xe_tessellation;\n" \
    "\tfloat4 xe_clip_planes[6];\n" \
    "};\n" \
    "cbuffer XeBoolLoop : register(b3, space0) {\n" \
    "\tuint4 xe_b[2];\n" \
    "\tuint4 xe_i[8];\n" \
    "};\n" \
    "cbuffer XeFetch : register(b4, space0) {\n" \
    "\tuint4 xe_f[48];\n" \
    "\tuint4 xe_fetch_derived[32];\n" \
    "};\n" \
    "\n" \
    "// SPIR-V OpBitFieldUExtract / OpBitFieldSExtract (offset + count <= 32; count 0 reads 0)\n" \
    "uint xe_ubfe(uint x, uint offset, uint count) {\n" \
    "\treturn count == 0u ? 0u : ((x >> offset) & (0xFFFFFFFFu >> (32u - count)));\n" \
    "}\n" \
    "int xe_sbfe(uint x, uint offset, uint count) {\n" \
    "\treturn count == 0u ? 0 : (int(x << (32u - offset - count)) >> (32u - count));\n" \
    "}\n" \
    "\n" \
    "// Xenos Endian: 0 none, 1 8in16, 2 8in32, 3 16in32\n" \
    "uint4 xe_endian_swap(uint4 w, uint e) {\n" \
    "\tuint4 s1 = ((w & 0x00FF00FFu) << 8u) | ((w >> 8u) & 0x00FF00FFu);\n" \
    "\tuint4 s2 = (s1 << 16u) | (s1 >> 16u);\n" \
    "\tuint4 s3 = (w << 16u) | (w >> 16u);\n" \
    "\tuint4 r = (e == 1u) ? s1 : w;\n" \
    "\tr = (e == 2u) ? s2 : r;\n" \
    "\tr = (e == 3u) ? s3 : r;\n" \
    "\treturn r;\n" \
    "}\n" \
    "\n"

#define HLSL_FLOAT_VS \
    "cbuffer XeFloatVS : register(b1, space0) {\n" \
    "\tfloat4 xe_c[256];\n" \
    "};\n"

#define HLSL_FLOAT_PS \
    "cbuffer XeFloatPS : register(b2, space0) {\n" \
    "\tfloat4 xe_c[256];\n" \
    "};\n"

#define HLSL_VERTEX_FETCH \
    "cbuffer XeVertexFetch : register(b5, space0) {\n" \
    "\tuint4 xe_stream[16];\n" \
    "\tuint4 xe_element[32];\n" \
    "\tuint4 xe_unpack[32];\n" \
    "\tfloat4 xe_denominator[32];\n" \
    "};\n" \
    "ByteAddressBuffer xe_vertex_streams[16] : register(t0, space2);\n"

#define HLSL_MEMEXPORT \
    "RWByteAddressBuffer xe_memexport_buffers[4] : register(u0, space2);\n"

#define HLSL_INTERFACE_COMMON \
    "\tfloat4 l0 : TEXCOORD0;\n" \
    "\tfloat4 l1 : TEXCOORD1;\n" \
    "\tfloat4 l2 : TEXCOORD2;\n" \
    "\tfloat4 l3 : TEXCOORD3;\n" \
    "\tfloat4 l4 : TEXCOORD4;\n" \
    "\tfloat4 l5 : TEXCOORD5;\n" \
    "\tfloat4 l6 : TEXCOORD6;\n" \
    "\tfloat4 l7 : TEXCOORD7;\n" \
    "\tfloat4 l8 : TEXCOORD8;\n" \
    "\tfloat4 l9 : TEXCOORD9;\n" \
    "\tfloat4 l10 : TEXCOORD10;\n" \
    "\tfloat4 l11 : TEXCOORD11;\n" \
    "\tfloat4 l12 : TEXCOORD12;\n" \
    "\tfloat4 l13 : TEXCOORD13;\n" \
    "\tfloat4 l14 : TEXCOORD14;\n" \
    "\tfloat4 l15 : TEXCOORD15;\n" \
    "\tfloat4 l16 : COLOR0;\n" \
    "\tfloat4 l17 : COLOR1;\n" \
    "\tfloat4 l18 : COLOR2;\n" \
    "\tfloat4 l19 : COLOR3;\n" \
    "\tfloat4 l20 : POSITION0;\n" \
    "\tfloat4 l21 : POSITION1;\n" \
    "\tfloat4 l22 : POSITION2;\n" \
    "\tfloat4 l23 : POSITION3;\n" \
    "\tfloat4 l24 : NORMAL0;\n" \
    "\tfloat4 l25 : NORMAL1;\n" \
    "\tfloat4 l26 : TANGENT0;\n" \
    "\tfloat4 l27 : BINORMAL0;\n" \
    "\tfloat2 point_coord : XESPRITETEXCOORD;\n" \
    "\tfloat point_size : XEPSIZE;\n" \
    "\tfloat4 position : SV_Position;\n"

#define HLSL_TESS_TYPES \
    "struct XeTessControlPoint {\n" \
    "\tfloat edge_factor : XETESSFACTOR;\n" \
    "};\n" \
    "struct XeTessFactors {\n" \
    "\tfloat edges[3] : SV_TessFactor;\n" \
    "\tfloat inside : SV_InsideTessFactor;\n" \
    "};\n" \
    "\n"

#define HLSL_INTERFACE \
    "struct XeInterface {\n" HLSL_INTERFACE_COMMON "\tfloat4 clip_distance_0 : SV_ClipDistance0;\n\tfloat2 clip_distance_1 : SV_ClipDistance1;\n};\n\n"
#define HLSL_PS_INPUT "struct XePSInput {\n" HLSL_INTERFACE_COMMON "};\n\n"

// after HLSL_PRELUDE HLSL_TESS_TYPES
#define HLSL_TESS_VS_MAIN \
    "[RootSignature(XE_ROOT_SIGNATURE)]\n" \
    "XeTessControlPoint main(uint xe_vertex_id : SV_VertexID) {\n" \
    "\tfloat4 tess = xe_tessellation;\n" \
    "\tuint endian = asuint(tess.z);\n" \
    "\tuint w = xe_vertex_id;\n" \
    "\tuint s8in16 = ((w & 0x00FF00FFu) << 8u) | ((w >> 8u) & 0x00FF00FFu);\n" \
    "\tuint s16in32 = (w << 16u) | (w >> 16u);\n" \
    "\tuint s8in32 = (s8in16 << 16u) | (s8in16 >> 16u);\n" \
    "\tuint r = (endian == 1u) ? s8in16 : w;\n" \
    "\tr = (endian == 2u) ? s8in32 : r;\n" \
    "\tr = (endian == 3u) ? s16in32 : r;\n" \
    "\tfloat factor = asfloat(r) + 1.0;\n" \
    "\tXeTessControlPoint o;\n" \
    "\to.edge_factor = clamp(factor, tess.x, tess.y);\n" \
    "\treturn o;\n" \
    "}\n"

// after HLSL_PRELUDE HLSL_TESS_TYPES
#define HLSL_TESS_HS_MAIN \
    "XeTessFactors xe_patch_constants(InputPatch<XeTessControlPoint, 3> xe_ip) {\n" \
    "\tXeTessFactors o;\n" \
    "\to.edges[0] = xe_ip[1].edge_factor;\n" \
    "\to.edges[1] = xe_ip[2].edge_factor;\n" \
    "\to.edges[2] = xe_ip[0].edge_factor;\n" \
    "\to.inside = min(min(xe_ip[0].edge_factor, xe_ip[1].edge_factor), xe_ip[2].edge_factor);\n" \
    "\treturn o;\n" \
    "}\n" \
    "\n" \
    "[RootSignature(XE_ROOT_SIGNATURE)]\n" \
    "[domain(\"tri\")]\n" \
    "[partitioning(\"fractional_even\")]\n" \
    "[outputtopology(\"triangle_cw\")]\n" \
    "[outputcontrolpoints(1)]\n" \
    "[patchconstantfunc(\"xe_patch_constants\")]\n" \
    "XeTessControlPoint main(InputPatch<XeTessControlPoint, 3> xe_ip, uint xe_id : SV_OutputControlPointID) {\n" \
    "\treturn xe_ip[0];\n" \
    "}\n"

// after HLSL_PRELUDE HLSL_INTERFACE
#define HLSL_POINT_GS_MAIN \
    "[RootSignature(XE_ROOT_SIGNATURE)]\n" \
    "[maxvertexcount(4)]\n" \
    "void main(point XeInterface xe_v[1], inout TriangleStream<XeInterface> xe_stream) {\n" \
    "\tXeInterface c = xe_v[0];\n" \
    "\tfloat2 radius = (((0.5 * c.point_size) * xe_pixel_scale.xy) * xe_point.zw) * c.position.w;\n" \
    "\tconst float2 corners[4] = { float2(-1.0, 1.0), float2(1.0, 1.0), float2(-1.0, -1.0), float2(1.0, -1.0) };\n" \
    "\t[unroll] for (uint i = 0u; i < 4u; ++i) {\n" \
    "\t\tXeInterface o = c;\n" \
    "\t\to.position.xy = c.position.xy + (corners[i] * radius);\n" \
    "\t\to.point_coord = float2((corners[i].x * 0.5) + 0.5, 0.5 - (corners[i].y * 0.5));\n" \
    "\t\txe_stream.Append(o);\n" \
    "\t}\n" \
    "\txe_stream.RestartStrip();\n" \
    "}\n"

#endif
