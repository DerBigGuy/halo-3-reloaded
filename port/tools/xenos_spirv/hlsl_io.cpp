// HLSL backend: stage interface, vertex fetch, texture fetch, memory export and the module text. Each function is the
// HLSL form of the io.cpp function of the same name without the hl_ prefix, statement for operation.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "hlsl.h"
#include "hlsl_text.h"

namespace xenos {

// ---- stage interface ----

void hl_stage_inputs(H *h) {
    switch (h->model) {
    case Model_Vertex: {
        // SV_VertexID excludes BaseVertexLocation / StartVertexLocation (gl_VertexIndex includes them): the D3D12
        // device folds them into xe_vertex.x (xenos.h D3D12)
        Str idx = hl_tmp(h, "int", "int(xe_vertex_id) + int(xe_vertex.x)");
        hl_line(h, "%s = float4(float(%s), 0.0, 0.0, 0.0);", hl_reg(h, 0, false), idx);
        break;
    }
    case Model_Tess_Eval: {
        // SV_DomainLocation.xyz -> r0.zyx as gl_TessCoord (Xenia, both backends)
        hl_line(h, "%s = float4(xe_domain.z, xe_domain.y, xe_domain.x, 1.0);", hl_reg(h, 0, false));
        Str patch = hl_tmp(h, "float", "float(int(xe_primitive_id) + int(xe_vertex.x))");
        if (h->n_regs > 1) hl_line(h, "%s = float4(%s, 0.0, 0.0, 0.0);", hl_reg(h, 1, false), patch);
        break;
    }
    case Model_Compute: {
        Str x = hl_tmp(h, "uint", "xe_global_id.x");
        hl_line(h, "if (%s >= xe_vertex.z) return;", x);
        Str idx = hl_tmp(h, "uint", tfmt("%s + xe_vertex.y", x));
        hl_line(h, "%s = float4(float(%s), 0.0, 0.0, 0.0);", hl_reg(h, 0, false), idx);
        break;
    }
    case Model_Fragment: {
        u32 used = 0;
        for (const Interpolator &v : h->c->interpolators) {
            u32 loc = interface_location(v.usage, v.index);
            if ((used & (1u << loc)) != 0 || v.reg >= h->n_regs) continue;
            used |= 1u << loc;
            if (loc >= HLSL_INTERFACE_SLOTS) {
                h->err = tfmt("D3D12 interface: location %d (%s%d) has no slot", loc, decl_usage_name(v.usage), v.index);
                return;
            }
            hl_line(h, "%s = xe_in.l%d; // %s%d", hl_reg(h, v.reg, false), loc, decl_usage_name(v.usage), v.index);
        }
        h->meta.ps_inputs = used;
        // param gen (the Xenos PsParamGen: VPOS / VFACE / SPRITETEXCOORD) into the register after the interpolators
        u32 pg = (u32)h->c->interpolators.len;
        if (pg < h->n_regs) {
            h->meta.param_gen = (int)pg;
            Str pos = hl_tmp(h, "float4", "xe_in.position");
            Str fl = hl_tmp(h, "float2", tfmt("floor(%s.xy)", pos));
            Str g = hl_tmp(h, "float2", tfmt("(%s * xe_pixel_scale.xy) + xe_pixel_scale.zw", fl));
            if (param_gen_centred(h->p, pg)) {
                // HALO3_RES_SCALE: the host pixel's centre less half a guest pixel (param_gen_centred)
                Str hh = hl_tmp(h, "float2", "(xe_pixel_scale.xy * 0.5) - ((float2)0.5)");
                g = hl_tmp(h, "float2", tfmt("max(%s + %s, (float2)0.0)", g, hh));
            }
            if (h->p->guest_grid.sampler_mask != 0) {
                h->mask_pixel_scale = hl_tmp(h, "float", "xe_pixel_scale.x * xe_ndc_scale.w");
                h->mask_pixel_position =
                    hl_tmp(h, "float2", tfmt("max(%s * xe_ndc_scale.w + (xe_ndc_scale.w - 1.0) * 0.5, 0.0)", g));
            }
            g = hl_tmp(h, "float2", tfmt("abs(%s)", g));
            Str point = hl_tmp(h, "bool", tfmt("(xe_alpha_test.z & %s) != 0u", hl_ulit(SYS_FLAG_POINT_PRIMITIVE)));
            // Vulkan rasterizes points front-facing; the D3D12 point sprite quads (helper point GS) are too, whatever
            // FrontCounterClockwise says
            Str back = hl_tmp(h, "bool", tfmt("!xe_front_face && !%s", point));
            Str gx = hl_tmp(h, "uint", tfmt("asuint(%s.x)", g));
            gx = hl_tmp(h, "uint", tfmt("%s ? (%s | 0x80000000u) : %s", back, gx, gx));
            Str gy = hl_tmp(h, "uint", tfmt("asuint(%s.y)", g));
            gy = hl_tmp(h, "uint", tfmt("%s ? (%s | 0x80000000u) : %s", point, gy, gy));
            // the sprite coordinates come from the point GS (zero for other primitives, selected away)
            Str pc = hl_tmp(h, "float2", "clamp(xe_in.point_coord, (float2)0.0, (float2)1.0)");
            Str ps = hl_tmp(h, "float", tfmt("%s ? %s.x : 0.0", point, pc));
            Str pt = hl_tmp(h, "float", tfmt("%s ? %s.y : 0.0", point, pc));
            hl_line(h, "%s = float4(asfloat(%s), asfloat(%s), %s, %s);", hl_reg(h, pg, false), gx, gy, ps, pt);
        }
        break;
    }
    }
}

void hl_stage_outputs(H *h) {
    switch (h->model) {
    case Model_Vertex: case Model_Tess_Eval: {
        Str pos = hl_tmp(h, "float4", "oPos");
        Str w = hl_tmp(h, "float", tfmt("%s.w", pos));
        hl_line(h, "precise float4 xe_position = (%s * xe_ndc_scale) + (xe_ndc_offset * %s);", pos, w);
        hl_line(h, "xe_position.w = %s;", w);
        hl_line(h, "xe_out.position = xe_position;");
        // user clip planes (as the SPIR-V ClipDistance): a disabled plane is zero, distance 0, never clipped
        hl_line(h, "xe_out.clip_distance_0 = float4(dot(xe_position, xe_clip_planes[0]), dot(xe_position, xe_clip_planes[1]), dot(xe_position, xe_clip_planes[2]), dot(xe_position, xe_clip_planes[3]));");
        hl_line(h, "xe_out.clip_distance_1 = float2(dot(xe_position, xe_clip_planes[4]), dot(xe_position, xe_clip_planes[5]));");
        if (h->meta.point_size) {
            // the host point diameter in host pixels (as PointSize), for the point sprite GS
            Str s = hl_tmp(h, "float", "clamp(oPts.x, xe_point.x, xe_point.y)");
            hl_line(h, "xe_out.point_size = %s / xe_pixel_scale.x;", s);
        }
        u32 used = 0;
        for (const Interpolator &v : h->c->interpolators) {
            u32 loc = interface_location(v.usage, v.index);
            if ((used & (1u << loc)) != 0 || v.reg >= 16) continue;
            used |= 1u << loc;
            if (loc >= HLSL_INTERFACE_SLOTS) {
                h->err = tfmt("D3D12 interface: location %d (%s%d) has no slot", loc, decl_usage_name(v.usage), v.index);
                return;
            }
            hl_line(h, "xe_out.l%d = o%d; // %s%d", loc, v.reg, decl_usage_name(v.usage), v.index);
        }
        h->meta.vs_outputs = used;
        hl_line(h, "return xe_out;");
        break;
    }
    case Model_Fragment: {
        if (h->meta.color_outputs & 1) {
            // alpha test on oC0.a: Xenos CompareFunction bits (1 less, 2 equal, 4 greater), 7 = always
            Str fn = hl_tmp(h, "uint", "xe_alpha_test.x");
            Str ref = hl_tmp(h, "float", "asfloat(xe_alpha_test.y)");
            Str a = hl_tmp(h, "float", "oC0.w");
            Str lt = hl_tmp(h, "bool", tfmt("(%s < %s) && ((%s & 1u) != 0u)", a, ref, fn));
            Str eq = hl_tmp(h, "bool", tfmt("(%s == %s) && ((%s & 2u) != 0u)", a, ref, fn));
            Str gt = hl_tmp(h, "bool", tfmt("(%s > %s) && ((%s & 4u) != 0u)", a, ref, fn));
            Str pass = hl_tmp(h, "bool", tfmt("((%s || %s) || %s) || (%s == 7u)", lt, eq, gt, fn));
            hl_line(h, "if (!%s) discard;", pass);
        }
        if (h->meta.color_outputs != 0 || h->meta.depth_output) hl_line(h, "XePSOutput xe_out;");
        for (u32 i = 0; i < 4; i++) {
            if ((h->meta.color_outputs & (1u << i)) == 0) continue;
            hl_line(h, "xe_out.oC%d = oC%d * xe_color_exp_bias.%s;", i, i, XYZW_STR[i]);
        }
        // clamped as the SPIR-V FragDepth
        if (h->meta.depth_output) hl_line(h, "xe_out.depth = saturate(oDepth.x);");
        if (h->meta.color_outputs != 0 || h->meta.depth_output) hl_line(h, "return xe_out;");
        break;
    }
    case Model_Compute:
        break;
    }
}

// ---- vertex fetch ----

static Str hl_vfetch_declaration_swizzle(H *h, Str val, Str flags);
static void hl_vfetch_decode_fn(H *h);

void hl_emit_vfetch(H *h, Instr *in) {
    if (!(h->stage == Stage_Vertex && h->p->vfetch_count > 0)) return;
    Vertex_Fetch *f = &in->vf;
    Vertex_Fetch *full = &in->vf_full;
    // the vertex element the D3D runtime patches into this vfetch
    int k = -1;
    for (isize i = 0; i < h->c->vertex_elements.len; i++)
        if (h->c->vertex_elements[i].address == in->address) k = (int)i;
    if (k < 0) k = 31; // not in the patch list: element 31 (left unbound = zeros unless the device fills it)
    h->meta.vertex_elements = tmax(h->meta.vertex_elements, k + 1);
    Str el = hl_tmp(h, "uint4", tfmt("xe_element[%d]", k));
    Str stream = hl_tmp(h, "uint", tfmt("%s.x & 15u", el));
    Str st = hl_tmp(h, "uint4", tfmt("xe_stream[%s]", stream));
    Str offset = hl_tmp(h, "uint", tfmt("%s.y", el));
    Str flags = hl_tmp(h, "uint", tfmt("%s.w", el));
    Str size = hl_tmp(h, "uint", tfmt("%s.z", st));
    Str sw = hl_tmp(h, "uint", tfmt("%s.w", st));
    Str stride = hl_tmp(h, "uint", tfmt("%s & 0xFFFFu", sw));
    Str endian = hl_tmp(h, "uint", tfmt("(%s >> 16u) & 3u", sw));
    // index from the source register
    Str src = hl_tmp(h, "float4", hl_reg(h, full->src_reg, full->src_rel));
    Str fi = hl_tmp(h, "float", hl_comp(src, full->src_swz));
    if (full->index_rounded) fi = hl_tmp(h, "float", tfmt("%s + 0.5", fi));
    Str idx = hl_tmp(h, "int", tfmt("int(floor(%s))", fi));
    Str byte_addr = hl_tmp(h, "int", tfmt("(%s * int(%s)) + int(%s)", idx, stride, offset));
    Str nonneg = hl_tmp(h, "bool", tfmt("%s >= 0", idx));
    Str ba = hl_tmp(h, "uint", tfmt("uint(%s)", byte_addr));
    // stream.x: the byte offset of vertex 0 in the stream's raw view (D3D12; the Vulkan address low half)
    Str words[4];
    for (u32 j = 0; j < 4; j++) {
        Str end = hl_tmp(h, "uint", tfmt("%s + %du", ba, 4 * (j + 1)));
        Str ok = hl_tmp(h, "bool", tfmt("%s && (%s <= %s)", nonneg, end, size));
        Str wi = hl_tmp(h, "uint", tfmt("%s ? ((%s >> 2u) + %du) : 0u", ok, ba, j));
        Str w = hl_tmp(h, "uint", tfmt("xe_vertex_streams[%s].Load(%s.x + (%s << 2u))", stream, st, wi));
        words[j] = hl_tmp(h, "uint", tfmt("%s ? %s : 0u", ok, w));
    }
    Str wv = hl_tmp(h, "uint4", tfmt("uint4(%s, %s, %s, %s)", words[0], words[1], words[2], words[3]));
    wv = hl_tmp(h, "uint4", tfmt("xe_endian_swap(%s, %s)", wv, endian));
    hl_vfetch_decode_fn(h);
    Str val = hl_tmp(h, "float4", tfmt("xe_vfetch_decode(%s, xe_unpack[%d], xe_denominator[%d])", wv, k, k));
    val = hl_vfetch_declaration_swizzle(h, val, flags);
    hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, val);
}

// The declaration type's swizzle (as vfetch_declaration_swizzle)
static Str hl_vfetch_declaration_swizzle(H *h, Str val, Str flags) {
    Str has = hl_tmp(h, "bool", tfmt("(%s & %s) != 0u", flags, hl_ulit(VF_HAS_SWIZZLE)));
    Str comps[4];
    for (u32 k = 0; k < 4; k++) {
        Str s = hl_tmp(h, "uint", tfmt("(%s >> %du) & 7u", flags, VF_SWIZZLE_SHIFT + 3 * k));
        // 0-3: that component, 5: one, 4 / 6 / 7: zero
        Str picked = hl_tmp(h, "float", tfmt("%s[%s & 3u]", val, s));
        Str constant = hl_tmp(h, "float", tfmt("(%s == 5u) ? 1.0 : 0.0", s));
        Str c = hl_tmp(h, "float", tfmt("(%s < 4u) ? %s : %s", s, picked, constant));
        comps[k] = hl_tmp(h, "float", tfmt("%s ? %s : %s", has, c, hl_comp(val, k)));
    }
    return hl_tmp(h, "float4", tfmt("float4(%s, %s, %s, %s)", comps[0], comps[1], comps[2], comps[3]));
}

// float4 xe_vfetch_decode(uint4 words, uint4 unpack, float4 denominator): as vfetch_decode_fn. (The word index of a
// component is masked to the four words: the device never sets bit 7 of a layout byte, where SPIR-V's dynamic
// extract would be undefined.)
static void hl_vfetch_decode_fn(H *h) {
    if (h->fn_vdecode) return;
    h->fn_vdecode = true;
    Buf *s = &h->fns;
    s->str("float4 xe_vfetch_decode(uint4 wv, uint4 un, float4 den) {\n");
    s->str("\tuint layout = un.x;\n\tuint widths = un.y;\n\tuint mode_flags = un.z;\n\tuint4 raw;\n\tint4 sx;\n\tuint4 width;\n");
    for (u32 c = 0; c < 4; c++) {
        sb_fmt(s, "\t{\n\t\tuint at = (layout >> %du) & 0xFFu;\n\t\tuint bit = at & 31u;\n\t\tuint word = wv[(at >> 5u) & 3u];\n", 8 * c);
        sb_fmt(s, "\t\twidth.%s = (widths >> %du) & 0xFFu;\n", XYZW_STR[c], 8 * c);
        sb_fmt(s, "\t\traw.%s = xe_ubfe(word, bit, width.%s);\n", XYZW_STR[c], XYZW_STR[c]);
        sb_fmt(s, "\t\tsx.%s = xe_sbfe(word, bit, width.%s);\n\t}\n", XYZW_STR[c], XYZW_STR[c]);
    }
    sb_fmt(s, "\tbool is_signed = (mode_flags & %s) != 0u;\n", hl_ulit(VF_SIGNED));
    sb_fmt(s, "\tbool integer = (mode_flags & %s) != 0u;\n", hl_ulit(VF_INTEGER));
    sb_fmt(s, "\tbool no_zero = (mode_flags & %s) != 0u;\n", hl_ulit(VF_NO_ZERO));
    sb_fmt(s, "\tuint mode = (mode_flags >> %du) & 3u;\n", (u32)VF_MODE_SHIFT);
    // fixed point
    s->str("\tfloat4 x = is_signed ? float4(sx) : float4(raw);\n");
    s->str("\tfloat4 xn = no_zero ? ((x * 2.0) + 1.0) : x;\n");
    s->str("\tfloat4 q = xn / den;\n");
    s->str("\tbool clamped = is_signed && !no_zero;\n");
    s->str("\tq = clamped ? max(q, (float4)-1.0) : q;\n");
    s->str("\tfloat4 fixed_point = integer ? x : q;\n");
    s->str("\tfixed_point = select(width != 0u, fixed_point, (float4)0.0);\n");
    // floats
    s->str("\tfloat4 halves = float4(f16tof32(raw.x), f16tof32(raw.y), f16tof32(raw.z), f16tof32(raw.w));\n");
    sb_fmt(s, "\tfloat4 val = (mode == %du) ? halves : ((mode == %du) ? asfloat(raw) : fixed_point);\n", (u32)VF_MODE_HALF,
           (u32)VF_MODE_FLOAT);
    s->str("\treturn val * asfloat(un.w);\n}\n\n");
}

// ---- texture fetch ----

static Str hl_texture_var(H *h, u32 fetch, u32 kind) {
    static const char *const dn[4] = {"2d", "3d", "cube", "stacked"};
    Str name = tfmt("xe_tf%d_%s", fetch, dn[kind]);
    u32 key = fetch | kind << 8;
    if (!h->tex.has(key)) {
        h->tex.set(key, true);
        static const char *const types[4] = {"Texture2D<float4>", "Texture3D<float4>", "TextureCube<float4>",
                                             "Texture2DArray<float4>"};
        static const u32 bases[4] = {BINDING_TEX_2D, BINDING_TEX_3D, BINDING_TEX_CUBE, BINDING_TEX_STACKED};
        sb_fmt(&h->decls, "%s %s : register(t%d, space%d);\n", types[kind], name, bases[kind] + fetch, (u32)SET_TEXTURES);
    }
    return name;
}

static Str hl_sampler_var(H *h, u32 fetch, u32 variant) {
    Str name = tfmt("xe_tf%d_sampler%d", fetch, variant);
    u32 key = fetch | variant << 8;
    if (!h->smp.has(key)) {
        h->smp.set(key, true);
        sb_fmt(&h->decls, "SamplerState %s : register(s%d, space%d);\n", name,
               (u32)BINDING_SAMPLER + (u32)SAMPLER_VARIANT_STRIDE * variant + fetch, (u32)SET_TEXTURES);
    }
    return name;
}

// a dword of the fetch constants (XeFetch.f, dword dw)
static Str hl_fetch_dword(H *h, u32 dw) { return hl_tmp(h, "uint", tfmt("xe_f[%d].%s", dw >> 2, XYZW_STR[dw & 3])); }

struct HV3 {
    Str v[3];
};

static Str hl_sample(H *h, Texture_Fetch *f, u32 kind, Str coord) {
    u32 fc = f->const_index;
    u32 variant = sampler_variant(f);
    bool found = false;
    for (const Texture_Use &u : h->meta.textures)
        if (u.fetch == fc && u.dim == kind && u.sampler == variant) found = true;
    if (!found) h->meta.textures.push(Texture_Use{fc, kind, variant});
    Str iv = hl_texture_var(h, fc, kind);
    Str sv = hl_sampler_var(h, fc, variant);
    bool frag = h->model == Model_Fragment;
    // LOD: instruction LODBias (+ register LOD); the fetch constant's LOD bias is the host sampler's MipLODBias
    float bias = (float)f->lod_bias / 16.0f;
    Str lod = hl_flit(bias);
    if (f->use_reg_lod) lod = hl_tmp(h, "float", tfmt("xe_lod + %s", lod));
    if (f->use_comp_lod && f->use_reg_gradients) {
        // register gradients (setGradientH/V), scaled by 2^(bias + register LOD) as Xenia does
        int gn = kind == TEX_2D || kind == TEX_STACKED ? 2 : 3;
        Str scale = hl_tmp(h, "float", tfmt("exp2(%s)", lod));
        Str gh = hl_tmp(h, "float3", tfmt("xe_grad_h * %s", scale));
        Str gv = hl_tmp(h, "float3", tfmt("xe_grad_v * %s", scale));
        if (gn == 2) {
            gh = tfmt("%s.xy", gh);
            gv = tfmt("%s.xy", gv);
        }
        return hl_tmp(h, "float4", tfmt("%s.SampleGrad(%s, %s, %s, %s)", iv, sv, coord, gh, gv));
    }
    if (frag && f->use_comp_lod) {
        if (kind == TEX_2D && h->mask_pixel_position.n != 0 && (h->p->guest_grid.sampler_mask & (1u << fc)) != 0) {
            // Same four guest-centre samples and gradients as sample_guest_grid in io.cpp.
            Str phase = hl_tmp(h, "float2", tfmt("frac(%s)", h->mask_pixel_position));
            Str dx = hl_tmp(h, "float2", tfmt("ddx(%s) / %s", coord, h->mask_pixel_scale));
            Str dy = hl_tmp(h, "float2", tfmt("ddy(%s) / %s", coord, h->mask_pixel_scale));
            Str corner = hl_tmp(h, "float2", tfmt("%s - %s.x * %s - %s.y * %s", coord, phase, dx, phase, dy));
            Str gx = hl_tmp(h, "float2", tfmt("%s * exp2(%s)", dx, lod));
            Str gy = hl_tmp(h, "float2", tfmt("%s * exp2(%s)", dy, lod));
            Str samples[4];
            Str points[4] = {corner, tfmt("%s + %s", corner, dx), tfmt("%s + %s", corner, dy),
                             tfmt("%s + %s + %s", corner, dx, dy)};
            for (int i = 0; i < 4; i++)
                samples[i] = hl_tmp(h, "float4", tfmt("%s.SampleGrad(%s, %s, %s, %s)", iv, sv, points[i], gx, gy));
            return hl_tmp(h, "float4", tfmt("lerp(lerp(%s, %s, %s.x), lerp(%s, %s, %s.x), %s.y)", samples[0], samples[1],
                                            phase, samples[2], samples[3], phase, phase));
        }
        if (f->use_reg_lod || bias != 0) return hl_tmp(h, "float4", tfmt("%s.SampleBias(%s, %s, %s)", iv, sv, coord, lod));
        return hl_tmp(h, "float4", tfmt("%s.Sample(%s, %s)", iv, sv, coord));
    }
    if (frag && kind == TEX_CUBE) {
        // Halo 3 PC MCC (environment_mapping.fx): bias explicit-LOD cubemap fetches by screen-space
        // derivative of the normalized direction to eliminate 1px bevel/silhouette rim aliasing.
        Str dir = hl_tmp(h, "float3", tfmt("normalize(%s)", coord));
        Str gx = hl_tmp(h, "float", tfmt("length(ddx(%s))", dir));
        Str gy = hl_tmp(h, "float", tfmt("length(ddy(%s))", dir));
        Str base_lod = hl_tmp(h, "float", tfmt("(6.0 * sqrt(max(%s, %s))) - 0.6", gx, gy));
        lod = hl_tmp(h, "float", tfmt("max(%s, %s)", lod, base_lod));
    }
    return hl_tmp(h, "float4", tfmt("%s.SampleLevel(%s, %s, %s)", iv, sv, coord, lod));
}

// a volume filter's linear choice: "true", "false" or a bool temporary (fetch constant dword 4); *point: always point
static Str hl_vol_linear(H *h, u32 fc, u32 filter, u32 bit, bool *point) {
    *point = false;
    switch (filter) {
    case 1: return S("true");
    case 3: {
        Str d4 = hl_fetch_dword(h, fc * 6 + 4);
        return hl_tmp(h, "bool", tfmt("(%s & %s) != 0u", d4, hl_ulit(1u << bit)));
    }
    }
    *point = true;
    return S("false");
}

// wrap: l mod depth (floored); otherwise as is, the sampler clamping it to 0 .. depth - 1
static Str hl_layer(H *h, Str l, Str depth, Str wrap) {
    Str m = hl_tmp(h, "float", tfmt("%s - (%s * floor(%s / %s))", l, depth, l, depth));
    return hl_tmp(h, "float", tfmt("%s ? %s : %s", wrap, m, l));
}

// A tfetch3D of stacked 2D layers (as sample_stacked)
static Str hl_sample_stacked(H *h, Texture_Fetch *f, HV3 c, Str depth) {
    u32 fc = f->const_index;
    bool gradients = h->model == Model_Fragment && f->use_comp_lod;
    bool mag_point;
    Str mag = hl_vol_linear(h, fc, f->vol_mag_filter, 0, &mag_point);
    Str linear = mag;
    bool static_point = mag_point;
    if (gradients && (f->vol_min_filter != f->vol_mag_filter || f->vol_mag_filter == 3)) { // the filters may differ
        bool min_point;
        Str min_ = hl_vol_linear(h, fc, f->vol_min_filter, 1, &min_point);
        // layers per pixel: the larger screen-space change of the layer coordinate
        Str gz_h, gz_v;
        if (f->use_reg_gradients) {
            gz_h = hl_tmp(h, "float", "xe_grad_h.z");
            gz_v = hl_tmp(h, "float", "xe_grad_v.z");
        } else {
            gz_h = hl_tmp(h, "float", tfmt("ddx(%s)", c.v[2]));
            gz_v = hl_tmp(h, "float", tfmt("ddy(%s)", c.v[2]));
        }
        Str g = hl_tmp(h, "float", tfmt("max(abs(%s), abs(%s))", gz_h, gz_v));
        if (f->use_reg_gradients && f->unnormalized) g = hl_tmp(h, "float", tfmt("%s / %s", g, depth));
        Str minifying = hl_tmp(h, "bool", tfmt("(%s * %s) > 1.0", g, depth)); // NaN magnifies
        linear = hl_tmp(h, "bool", tfmt("%s ? %s : %s", minifying, min_, mag));
        static_point = mag_point && min_point;
    }
    Str z = hl_tmp(h, "float", tfmt("%s * %s", c.v[2], depth));
    if (!static_point) z = hl_tmp(h, "float", tfmt("%s ? (%s - 0.5) : %s", linear, z, z));
    Str l0 = hl_tmp(h, "float", tfmt("floor(%s)", z));
    Str d0 = hl_fetch_dword(h, fc * 6 + 0);
    Str wrap = hl_tmp(h, "bool", tfmt("((%s >> 16u) & 7u) == 0u", d0));
    Str s0 = hl_sample(h, f, TEX_STACKED, tfmt("float3(%s, %s, %s)", c.v[0], c.v[1], hl_layer(h, l0, depth, wrap)));
    if (static_point) return s0;
    Str l1 = hl_tmp(h, "float", tfmt("%s + 1.0", l0));
    Str s1 = hl_sample(h, f, TEX_STACKED, tfmt("float3(%s, %s, %s)", c.v[0], c.v[1], hl_layer(h, l1, depth, wrap)));
    Str frac = hl_tmp(h, "float", tfmt("%s ? (%s - %s) : 0.0", linear, z, l0));
    return hl_tmp(h, "float4", tfmt("%s + ((%s - %s) * %s)", s0, s1, s0, frac));
}

static Str hl_fetch_gamma(H *h, u32 fc, Str r);
static Str hl_weights(H *h, Texture_Fetch *f, HV3 c, HV3 sizes, int n);
static HV3 hl_fetch_sizes(H *h, u32 fc, u32 kind);
static HV3 hl_fetch_coords(H *h, Texture_Fetch *f, HV3 c, HV3 sizes, int n);

static Str hl_sel(H *h, Str c, Str x, Str y) { return hl_tmp(h, "float", tfmt("%s ? %s : %s", c, x, y)); }

void hl_emit_tfetch(H *h, Instr *in) {
    Texture_Fetch *f = &in->tf;
    Str src = hl_tmp(h, "float4", hl_reg(h, f->src_reg, f->src_rel));
    Str cx = hl_tmp(h, "float", hl_comp(src, f->src_swz & 3));
    Str cy = hl_tmp(h, "float", hl_comp(src, (f->src_swz >> 2) & 3));
    Str cz = hl_tmp(h, "float", hl_comp(src, (f->src_swz >> 4) & 3));
    bool frag = h->model == Model_Fragment;
    Str zero4 = hl_splat(4, 0);
    switch (f->op) {
    case Fetch_Set_Tex_Lod:
        hl_line(h, "xe_lod = %s;", cx);
        return;
    case Fetch_Set_Grad_H: case Fetch_Set_Grad_V:
        hl_line(h, "%s = float3(%s, %s, %s);", f->op == Fetch_Set_Grad_H ? "xe_grad_h" : "xe_grad_v", cx, cy, cz);
        return;
    case Fetch_Get_Gradients: {
        Str r = zero4;
        if (frag) r = hl_tmp(h, "float4", tfmt("float4(ddx(%s), ddy(%s), ddx(%s), ddy(%s))", cx, cx, cy, cy));
        hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, r);
        return;
    }
    case Fetch_Get_Border_Frac: case Fetch_Get_Comp_Tex_Lod:
        hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, zero4);
        return;
    case Fetch_Texture_Fetch: case Fetch_Get_Weights:
        break;
    default:
        hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, zero4);
        return;
    }
    u32 dim = 0;
    switch (f->dimension) {
    case 2: dim = 1; break;
    case 3: dim = 2; break;
    }
    u32 fc = f->const_index;
    HV3 coords = {{cx, cy, cz}};
    Str r = {};
    switch (dim) {
    case 2: {
        if (f->op == Fetch_Get_Weights) {
            hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, zero4); // cube lerp factors: unused by Halo 3
            return;
        }
        // cube: SC / TC in 1..2 and the face index (cube ALU instruction output) back to a direction (Xenia)
        Str sc = hl_tmp(h, "float", tfmt("(%s * 2.0) - 3.0", cx));
        Str tc = hl_tmp(h, "float", tfmt("(%s * 2.0) - 3.0", cy));
        Str face = hl_tmp(h, "uint", tfmt("uint(clamp(floor(%s), 0.0, 5.0))", cz));
        Str axis = hl_tmp(h, "uint", tfmt("%s >> 1u", face));
        Str neg = hl_tmp(h, "bool", tfmt("(%s & 1u) != 0u", face));
        Str sign = hl_tmp(h, "float", tfmt("%s ? -1.0 : 1.0", neg));
        Str nsc = hl_tmp(h, "float", tfmt("-%s", sc));
        Str ntc = hl_tmp(h, "float", tfmt("-%s", tc));
        Str is_x = hl_tmp(h, "bool", tfmt("%s == 0u", axis));
        Str is_y = hl_tmp(h, "bool", tfmt("%s == 1u", axis));
        // x major: (sign, -tc, neg ? sc : -sc); y major: (sc, sign, neg ? -tc : tc); z major: (neg ? -sc : sc, -tc, sign)
        Str x = hl_sel(h, is_x, sign, hl_sel(h, is_y, sc, hl_sel(h, neg, nsc, sc)));
        Str y = hl_sel(h, is_x, ntc, hl_sel(h, is_y, sign, ntc));
        Str zx = hl_sel(h, neg, sc, nsc);
        Str zy = hl_sel(h, is_y, hl_sel(h, neg, ntc, tc), sign);
        Str zz = hl_sel(h, is_x, zx, zy);
        r = hl_sample(h, f, TEX_CUBE, tfmt("float3(%s, %s, %s)", x, y, zz));
        break;
    }
    case 0: {
        HV3 sizes = hl_fetch_sizes(h, fc, TEX_2D);
        if (f->op == Fetch_Get_Weights) {
            hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, hl_weights(h, f, coords, sizes, 2));
            return;
        }
        if (h->mask_pixel_position.n != 0 && (h->p->guest_grid.sampler_mask & (1u << fc)) != 0) {
            Operand xo = {};
            xo.reg = h->p->guest_grid.xform;
            Str xform = hl_operand_raw(h, &xo);
            Str uv = hl_tmp(h, "float2", tfmt("%s * %s.xy + %s.zw", h->mask_pixel_position, xform, xform));
            uv = hl_tmp(h, "float2", tfmt("xe_ndc_scale.w < 1.0 ? %s : float2(%s, %s)", uv, cx, cy));
            coords.v[0] = hl_comp(uv, 0);
            coords.v[1] = hl_comp(uv, 1);
        }
        HV3 c = hl_fetch_coords(h, f, coords, sizes, 2);
        r = hl_sample(h, f, TEX_2D, tfmt("float2(%s, %s)", c.v[0], c.v[1]));
        break;
    }
    case 1: {
        // tfetch3D: a real 3D texture or stacked 2D layers, by the fetch constant's data dimension (dword 5 bits
        // 9-10: 2 = 3D) — both views are bound, the branch is dynamically uniform
        Str d5 = hl_fetch_dword(h, fc * 6 + 5);
        Str is3d = hl_tmp(h, "bool", tfmt("((%s >> 9u) & 3u) == 2u", d5));
        Str res = hl_tmp(h, "float4", "0.0");
        hl_open(h, "[branch] if (%s) {", is3d);
        {
            HV3 s3 = hl_fetch_sizes(h, fc, TEX_3D);
            if (f->op == Fetch_Get_Weights) {
                hl_line(h, "%s = %s;", res, hl_weights(h, f, coords, s3, 3));
            } else {
                HV3 c = hl_fetch_coords(h, f, coords, s3, 3);
                hl_line(h, "%s = %s;", res, hl_sample(h, f, TEX_3D, tfmt("float3(%s, %s, %s)", c.v[0], c.v[1], c.v[2])));
            }
        }
        h->indent -= 1;
        hl_line(h, "} else {");
        h->indent += 1;
        {
            HV3 ss = hl_fetch_sizes(h, fc, TEX_STACKED);
            if (f->op == Fetch_Get_Weights) {
                hl_line(h, "%s = %s;", res, hl_weights(h, f, coords, ss, 3));
            } else {
                hl_line(h, "%s = %s;", res, hl_sample_stacked(h, f, hl_fetch_coords(h, f, coords, ss, 3), ss.v[2]));
            }
        }
        hl_close(h);
        r = hl_tmp(h, "float4", res);
        if (f->op == Fetch_Get_Weights) {
            hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, r);
            return;
        }
        break;
    }
    }
    // GPUSIGN_GAMMA: degammaed here, after the swizzle, as Xenia does (the host image holds the raw codes)
    r = hl_fetch_gamma(h, fc, r);
    // the fetch constant's exp_adjust as the scale 2^exp_adjust (XeFetch.derived[n].y)
    r = hl_tmp(h, "float4", tfmt("%s * asfloat(xe_fetch_derived[%d].y)", r, fc));
    hl_store_fetch_result(h, f->dst_reg, f->dst_rel, f->dst_swz, r);
}

// float4 xe_pwl_gamma_to_linear(float4 gamma): as pwl_gamma_to_linear
static void hl_pwl_gamma_fn(H *h) {
    if (h->fn_gamma) return;
    h->fn_gamma = true;
    Buf *s = &h->fns;
    s->str("float4 xe_pwl_gamma_to_linear(float4 gamma) {\n");
    s->str("\tfloat4 g = saturate(gamma); // NaN to 0\n");
    sb_fmt(s, "\tbool4 ge3 = g >= %s;\n", hl_flit((float)(192.0 / 255.0)));
    sb_fmt(s, "\tfloat4 scale32 = select(ge3, (float4)%s, (float4)%s);\n", hl_flit((float)(8.0 / 1024.0)),
           hl_flit((float)(4.0 / 1024.0)));
    sb_fmt(s, "\tfloat4 offset32 = select(ge3, (float4)%s, (float4)%s);\n", hl_flit(-1024.0f), hl_flit(-256.0f));
    sb_fmt(s, "\tbool4 ge1 = g >= %s;\n", hl_flit((float)(64.0 / 255.0)));
    sb_fmt(s, "\tfloat4 scale10 = select(ge1, (float4)%s, (float4)%s);\n", hl_flit((float)(2.0 / 1024.0)),
           hl_flit((float)(1.0 / 1024.0)));
    sb_fmt(s, "\tfloat4 offset10 = select(ge1, (float4)%s, (float4)%s);\n", hl_flit(-64.0f), hl_flit(0.0f));
    sb_fmt(s, "\tbool4 ge2 = g >= %s;\n", hl_flit((float)(96.0 / 255.0)));
    s->str("\tfloat4 scale = select(ge2, scale32, scale10);\n");
    s->str("\tfloat4 offset = select(ge2, offset32, offset10);\n");
    // linear = gamma * (255 * 1024) * scale + offset; linear += trunc(linear * scale); linear /= 1023
    sb_fmt(s, "\tfloat4 lin = ((g * %s) * scale) + offset;\n", hl_flit((float)(255.0 * 1024.0)));
    s->str("\tlin = lin + trunc(lin * scale);\n");
    sb_fmt(s, "\treturn lin * %s;\n}\n\n", hl_flit((float)(1.0 / 1023.0)));
}

// GPUSIGN_GAMMA per result component (as fetch_gamma)
static Str hl_fetch_gamma(H *h, u32 fc, Str r) {
    hl_pwl_gamma_fn(h);
    Str m = hl_tmp(h, "uint", tfmt("xe_fetch_derived[%d].x", fc));
    Str mask = hl_tmp(h, "bool4", tfmt("(uint4(%s, %s, %s, %s) & uint4(1u, 2u, 4u, 8u)) != 0u", m, m, m, m));
    return hl_tmp(h, "float4", tfmt("select(%s, xe_pwl_gamma_to_linear(%s), %s)", mask, r, r));
}

// getWeights: bilinear lerp factors fract(coord * size + offset - 0.5) (as weights)
static Str hl_weights(H *h, Texture_Fetch *f, HV3 c, HV3 sizes, int n) {
    const i32 offs[3] = {f->offset_x, f->offset_y, f->offset_z};
    Str w[3] = {S("0.0"), S("0.0"), S("0.0")};
    for (int k = 0; k < n; k++) {
        Str texel = f->unnormalized ? c.v[k] : hl_tmp(h, "float", tfmt("%s * %s", c.v[k], sizes.v[k]));
        float o = (float)offs[k] * 0.5f + TEXEL_EPSILON - 0.5f;
        w[k] = hl_tmp(h, "float", tfmt("frac(%s + %s)", texel, hl_flit(o)));
    }
    return hl_tmp(h, "float4", tfmt("float4(%s, %s, %s, 0.0)", w[0], w[1], w[2]));
}

static Str hl_ux1(H *h, Str w, u32 off, u32 n) {
    return hl_tmp(h, "float", tfmt("float(((%s >> %du) & 0x%Xu) + 1u)", w, off, (1u << n) - 1));
}

// guest texture size (texels) for an image kind from fetch constant dword 2 (as fetch_sizes)
static HV3 hl_fetch_sizes(H *h, u32 fc, u32 kind) {
    Str d2 = hl_fetch_dword(h, fc * 6 + 2);
    switch (kind) {
    case TEX_3D: return HV3{{hl_ux1(h, d2, 0, 11), hl_ux1(h, d2, 11, 11), hl_ux1(h, d2, 22, 10)}};
    case TEX_STACKED: return HV3{{hl_ux1(h, d2, 0, 13), hl_ux1(h, d2, 13, 13), hl_ux1(h, d2, 26, 6)}};
    default: return HV3{{hl_ux1(h, d2, 0, 13), hl_ux1(h, d2, 13, 13), S("1.0")}};
    }
}

// normalized coordinates of a 2D / 3D / stacked fetch (as fetch_coords)
static HV3 hl_fetch_coords(H *h, Texture_Fetch *f, HV3 c, HV3 sizes, int n) {
    HV3 out = c;
    const i32 offs[3] = {f->offset_x, f->offset_y, f->offset_z};
    for (int k = 0; k < n; k++) {
        if (f->unnormalized) out.v[k] = hl_tmp(h, "float", tfmt("%s / %s", out.v[k], sizes.v[k]));
        float o = (float)offs[k] * 0.5f + TEXEL_EPSILON;
        Str d = hl_tmp(h, "float", tfmt("%s / %s", hl_flit(o), sizes.v[k]));
        out.v[k] = hl_tmp(h, "float", tfmt("%s + %s", out.v[k], d));
    }
    return out;
}

// ---- memory export ----

static void hl_memexport_store_fn(H *h);

// at `alloc export` and at the end: store every eM# written since the previous flush (as memexport_flush)
void hl_memexport_flush(H *h) {
    hl_memexport_store_fn(h);
    Str mask = hl_tmp(h, "uint", "xe_em_mask");
    hl_open(h, "if (%s != 0u) {", mask);
    Str ea = hl_tmp(h, "uint4", "asuint(eA)");
    for (u32 k = 0; k < 5; k++) {
        if ((h->p->exports & ((u64)1 << (EXPORT_DATA0 + k))) == 0) continue; // eM# the program never writes
        hl_line(h, "if ((%s & %s) != 0u) xe_memexport_store(%s, eM%d, %du);", mask, hl_ulit(1u << k), ea, k, k);
    }
    hl_line(h, "xe_em_mask = 0u;");
    hl_close(h);
}

// one dword from up to four fixed-point components (Direct3D conversion rules), as pack_fixed
static void hl_pack_fixed(Buf *s, const char *name, const char *v, const u32 widths[4]) {
    sb_fmt(s, "\t\tuint %s = 0u;\n", name);
    u32 shift = 0;
    for (u32 k = 0; k < 4; k++) {
        u32 wd = widths[k];
        if (wd == 0) continue;
        float umax = (float)(((u64)1 << wd) - 1);
        float smax = (float)(((u64)1 << (wd - 1)) - 1);
        sb_fmt(s, "\t\t{\n\t\t\tfloat c = %s.%s;\n\t\t\tc = isnan(c) ? 0.0 : c;\n", v, XYZW_STR[k]);
        // 0 unorm, 1 snorm, 2 uint, 3 sint
        sb_fmt(s, "\t\t\tuint un = uint((clamp(c, 0.0, 1.0) * %s) + 0.5);\n", hl_flit(umax));
        sb_fmt(s, "\t\t\tfloat sc = clamp(c, -1.0, 1.0) * %s;\n", hl_flit(smax));
        s->str("\t\t\tsc = sc + ((sc >= 0.0) ? 0.5 : -0.5);\n\t\t\tuint sn = asuint(int(sc));\n");
        // integer: round half away from zero (Direct3D conversion rules, Xenia), clamped to keep the conversion defined
        sb_fmt(s, "\t\t\tuint ui = uint(clamp(c + 0.5, 0.0, %s));\n", hl_flit(umax));
        s->str("\t\t\tfloat sr = c + ((c >= 0.0) ? 0.5 : -0.5);\n");
        sb_fmt(s, "\t\t\tuint si = asuint(int(clamp(sr, %s, %s)));\n", hl_flit(-smax - 1), hl_flit(smax));
        s->str("\t\t\tuint q = (numfmt == 1u) ? sn : un;\n\t\t\tq = (numfmt == 2u) ? ui : q;\n\t\t\tq = (numfmt == 3u) ? si : q;\n");
        sb_fmt(s, "\t\t\t%s = %s | ((q & 0x%Xu) << %du);\n\t\t}\n", name, name, (u32)(((u64)1 << wd) - 1), shift);
        shift += wd;
    }
}

// void xe_memexport_store(uint4 eA, float4 value, uint element): as memexport_store_fn, writing through the raw UAV
// of the matched XeSystem.memexport entry (entry e -> u{e} space2 at byte offset entry.z + dwords * 4)
static void hl_memexport_store_fn(H *h) {
    if (h->fn_mstore) return;
    h->fn_mstore = true;
    Buf *s = &h->fns;
    s->str("void xe_memexport_write(uint entry, uint address, uint value) {\n");
    s->str("\t[branch] if (entry == 0u) xe_memexport_buffers[0].Store(address, value);\n");
    s->str("\telse if (entry == 1u) xe_memexport_buffers[1].Store(address, value);\n");
    s->str("\telse if (entry == 2u) xe_memexport_buffers[2].Store(address, value);\n");
    s->str("\telse xe_memexport_buffers[3].Store(address, value);\n}\n\n");
    s->str("void xe_memexport_store(uint4 ea, float4 v, uint k) {\n");
    s->str("\tuint base = ea.x & 0x3FFFFFFFu;\n\tuint index = ea.y & 0x7FFFFFu;\n\tuint fw = ea.z;\n\tuint count = ea.w & 0x7FFFFFu;\n");
    // the stream constant's fixed bits
    s->str("\tbool valid = all((ea >> uint4(30u, 23u, 20u, 23u)) == uint4(1u, 0x96u, 0x4B0u, 0x96u));\n");
    // the table entry whose range holds the stream's base (the first)
    s->str("\tbool found = false;\n\tuint size = 0u;\n\tuint skip = 0u;\n\tuint alo = 0u;\n\tuint entry = 0u;\n");
    for (int e = 0; e < 4; e++) {
        sb_fmt(s, "\t{\n\t\tuint4 me = xe_memexport_ranges[%d];\n\t\tuint d = base - me.x;\n\t\tbool m = (d < me.y) && !found;\n", e);
        sb_fmt(s, "\t\tsize = m ? me.y : size;\n\t\tskip = m ? d : skip;\n\t\talo = m ? me.z : alo;\n\t\tentry = m ? %du : entry;\n\t\tfound = found || m;\n\t}\n", e);
    }
    s->str("\tuint format = (fw >> 8u) & 0x3Fu;\n");
    // SurfaceNumberFormat: bit 16 signed, bit 17 integer (0 unorm, 1 snorm, 2 uint, 3 sint; float formats ignore it)
    s->str("\tuint numfmt = (fw >> 16u) & 3u;\n\tbool swap_rb = (fw & 0x80000u) != 0u;\n\tuint endian = fw & 7u;\n");
    s->str("\tbool is4 = format == 38u;\n\tbool is2 = ((format == 37u) || (format == 32u)) || (format == 26u);\n");
    s->str("\tuint elem = is4 ? 4u : (is2 ? 2u : 1u);\n\tuint ik = index + k;\n\tuint off = skip + (ik * elem);\n");
    s->str("\tbool in_count = ik < count;\n\tbool in_size = (off + elem) <= size;\n");
    s->str("\tbool go = (valid && found) && (in_count && in_size);\n");
    // formats this export packs; any other writes nothing
    s->str("\tbool known = false;\n");
    static const u32 known_formats[9] = {6, 7, 25, 26, 31, 32, 36, 37, 38};
    for (u32 kf : known_formats) sb_fmt(s, "\tknown = known || (format == %du);\n", kf);
    s->str("\tgo = go && known;\n\t[branch] if (go) {\n");
    s->str("\t\tfloat4 vv = swap_rb ? v.zyxw : v;\n\t\tuint4 bits = asuint(vv);\n");
    s->str("\t\tuint h01 = f32tof16(vv.x) | (f32tof16(vv.y) << 16u);\n\t\tuint h23 = f32tof16(vv.z) | (f32tof16(vv.w) << 16u);\n");
    static const u32 w8888[4] = {8, 8, 8, 8}, w2101010[4] = {10, 10, 10, 2}, w1616[4] = {16, 16, 0, 0};
    hl_pack_fixed(s, "p8888", "vv", w8888);
    hl_pack_fixed(s, "p2101010", "vv", w2101010);
    hl_pack_fixed(s, "p1616", "vv", w1616);
    hl_pack_fixed(s, "p1616b", "vv.zwxy", w1616);
    s->str("\t\tuint w0 = bits.x;\n");
    s->str("\t\tw0 = (format == 6u) ? p8888 : w0;\n\t\tw0 = (format == 7u) ? p2101010 : w0;\n");
    s->str("\t\tw0 = (format == 25u) ? p1616 : w0;\n\t\tw0 = (format == 26u) ? p1616 : w0;\n");
    s->str("\t\tw0 = (format == 31u) ? h01 : w0;\n\t\tw0 = (format == 32u) ? h01 : w0;\n");
    s->str("\t\tuint w1 = (format == 26u) ? p1616b : bits.y;\n\t\tw1 = (format == 32u) ? h23 : w1;\n");
    s->str("\t\tuint4 words = uint4(w0, w1, bits.z, bits.w);\n");
    // Endian128: 0-3 per dword, 4 8in64 (dword pairs swapped), 5 8in128 (dwords reversed)
    s->str("\t\tuint e32 = (endian >= 4u) ? 2u : endian;\n\t\twords = xe_endian_swap(words, e32);\n");
    s->str("\t\tuint4 pair = words.yxwz;\n\t\tuint4 rev = words.wzyx;\n");
    s->str("\t\twords = (endian == 4u) ? pair : words;\n\t\twords = (endian == 5u) ? rev : words;\n");
    s->str("\t\txe_memexport_write(entry, alo + (off << 2u), words.x);\n");
    for (u32 j = 1; j < 4; j++)
        sb_fmt(s, "\t\tif (%du < elem) xe_memexport_write(entry, alo + ((off + %du) << 2u), words.%s);\n", j, j, XYZW_STR[j]);
    s->str("\t}\n}\n\n");
}

// ---- the module text ----

Str hl_assemble(H *h) {
    Buf sb = {};
    sb_fmt(&sb, "// Xenos microcode -> HLSL (port/tools/xenos_spirv hlsl.cpp), ABI %d, %s, %d registers\n", (u32)ABI_VERSION,
           hl_profile(h->model), h->n_regs);
    sb.str(HLSL_PRELUDE);
    sb.str(h->stage == Stage_Vertex ? HLSL_FLOAT_VS : HLSL_FLOAT_PS);
    if (h->stage == Stage_Vertex && h->p->vfetch_count > 0) sb.str(HLSL_VERTEX_FETCH);
    if (h->p->memexport) sb.str(HLSL_MEMEXPORT);
    sb.str(h->decls.view());
    sb.str("\n");
    sb.str(h->model == Model_Fragment ? HLSL_PS_INPUT : HLSL_INTERFACE);
    bool ps_outputs = h->model == Model_Fragment && (h->meta.color_outputs != 0 || h->meta.depth_output);
    if (h->model == Model_Tess_Eval) sb.str(HLSL_TESS_TYPES);
    if (ps_outputs) {
        sb.str("struct XePSOutput {\n");
        for (u32 i = 0; i < 4; i++)
            if (h->meta.color_outputs & (1u << i)) sb_fmt(&sb, "\tfloat4 oC%d : SV_Target%d;\n", i, i);
        if (h->meta.depth_output) sb.str("\tfloat depth : SV_Depth;\n");
        sb.str("};\n\n");
    }
    sb.str(h->fns.view());
    sb.str("[RootSignature(XE_ROOT_SIGNATURE)]\n");
    switch (h->model) {
    case Model_Vertex:
        sb.str("XeInterface main(uint xe_vertex_id : SV_VertexID) {\n\tXeInterface xe_out = (XeInterface)0;\n");
        break;
    case Model_Tess_Eval:
        sb.str("[domain(\"tri\")]\nXeInterface main(XeTessFactors xe_factors, float3 xe_domain : SV_DomainLocation, uint xe_primitive_id : SV_PrimitiveID, const OutputPatch<XeTessControlPoint, 1> xe_patch) {\n\tXeInterface xe_out = (XeInterface)0;\n");
        break;
    case Model_Fragment:
        sb_fmt(&sb, "%s main(XePSInput xe_in, bool xe_front_face : SV_IsFrontFace) {\n", ps_outputs ? "XePSOutput" : "void");
        break;
    case Model_Compute:
        sb.str("[numthreads(64, 1, 1)]\nvoid main(uint3 xe_global_id : SV_DispatchThreadID) {\n");
        break;
    }
    sb.str(h->body.view());
    sb.str("}\n");
    return sb.view(); // the caller frees text.p
}

} // namespace xenos
