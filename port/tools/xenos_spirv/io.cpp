// Stage interface, vertex fetch, texture fetch and memory export (the SPIR-V translation, translate.h).
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "translate.h"

namespace xenos {

static u32 input_var(T *t, u32 ty, i32 builtin = -1, i32 location = -1, bool flat = false) {
    Builder *b = &t->b;
    u32 v = global_var(b, SC_Input, ty);
    if (builtin >= 0) decorate(b, v, Dec_BuiltIn, {(u32)builtin});
    if (location >= 0) decorate(b, v, Dec_Location, {(u32)location});
    if (flat) decorate(b, v, Dec_Flat);
    t->interface.push(v);
    return v;
}

static u32 output_var(T *t, u32 ty, i32 builtin = -1, i32 location = -1) {
    Builder *b = &t->b;
    u32 v = global_var(b, SC_Output, ty);
    if (builtin >= 0) decorate(b, v, Dec_BuiltIn, {(u32)builtin});
    if (location >= 0) decorate(b, v, Dec_Location, {(u32)location});
    t->interface.push(v);
    return v;
}

void stage_inputs(T *t) {
    Builder *b = &t->b;
    switch (t->model) {
    case Model_Vertex: {
        u32 vi = input_var(t, t->t_i, (i32)BI_VertexIndex);
        name(b, vi, S("gl_VertexIndex"));
        u32 off = bitcast(b, t->t_i, extract(b, t->t_u, sys_uvec4(t, Sys_Vertex), 0));
        u32 idx = op1(b, OpIAdd, t->t_i, {load(b, t->t_i, vi), off});
        u32 r0 = reg_ptr(t, 0, false);
        store(b, r0, op1(b, OpCompositeConstruct, t->t_v4,
                         {op1(b, OpConvertSToF, t->t_f, {idx}), const_f32(b, 0), const_f32(b, 0), const_f32(b, 0)}));
        break;
    }
    case Model_Tess_Eval: {
        u32 tc = input_var(t, b->t_vec[3], 13); // TessCoord
        u32 pid = input_var(t, t->t_i, 7);      // PrimitiveId
        name(b, tc, S("gl_TessCoord"));
        name(b, pid, S("gl_PrimitiveID"));
        u32 c = load(b, b->t_vec[3], tc);
        u32 r0 = reg_ptr(t, 0, false);
        store(b, r0, op1(b, OpCompositeConstruct, t->t_v4,
                         {extract(b, t->t_f, c, 2), extract(b, t->t_f, c, 1), extract(b, t->t_f, c, 0), const_f32(b, 1)}));
        u32 off = bitcast(b, t->t_i, extract(b, t->t_u, sys_uvec4(t, Sys_Vertex), 0));
        u32 patch = op1(b, OpConvertSToF, t->t_f, {op1(b, OpIAdd, t->t_i, {load(b, t->t_i, pid), off})});
        if (t->n_regs > 1) {
            u32 r1 = reg_ptr(t, 1, false);
            store(b, r1, op1(b, OpCompositeConstruct, t->t_v4, {patch, const_f32(b, 0), const_f32(b, 0), const_f32(b, 0)}));
        }
        break;
    }
    case Model_Compute: {
        u32 gid = input_var(t, b->t_uvec[3], (i32)BI_GlobalInvocationId);
        name(b, gid, S("gl_GlobalInvocationID"));
        u32 vx = sys_uvec4(t, Sys_Vertex);
        u32 x = extract(b, t->t_u, load(b, b->t_uvec[3], gid), 0);
        If f = if_begin(b, op1(b, OpUGreaterThanEqual, t->t_b, {x, extract(b, t->t_u, vx, 2)}));
        op0(b, OpReturn);
        b->block_open = false;
        if_end(b, f);
        u32 idx = op1(b, OpIAdd, t->t_u, {x, extract(b, t->t_u, vx, 1)});
        u32 r0 = reg_ptr(t, 0, false);
        store(b, r0, op1(b, OpCompositeConstruct, t->t_v4,
                         {op1(b, OpConvertUToF, t->t_f, {idx}), const_f32(b, 0), const_f32(b, 0), const_f32(b, 0)}));
        break;
    }
    case Model_Fragment: {
        u32 used = 0;
        for (const Interpolator &v : t->c->interpolators) {
            u32 loc = interface_location(v.usage, v.index);
            if ((used & (1u << loc)) != 0 || v.reg >= t->n_regs) continue;
            used |= 1u << loc;
            u32 iv = input_var(t, t->t_v4, -1, (i32)loc);
            name(b, iv, tfmt("in_%s%d", decl_usage_name(v.usage), v.index));
            u32 rp = reg_ptr(t, v.reg, false);
            store(b, rp, load(b, t->t_v4, iv));
        }
        t->meta.ps_inputs = used;
        // param gen (the Xenos PsParamGen: VPOS / VFACE / SPRITETEXCOORD) into the register after the interpolators:
        // |x| = guest pixel x, sign: back face; |y| = guest pixel y, sign: point primitive; |zw| = the point sprite
        // coordinates in [0, 1] (s left to right, t top to bottom) for a point list (the device sets
        // SYS_FLAG_POINT_PRIMITIVE), else 0 (a line would only set the sign of z: not modelled). Xbox shaders read
        // abs(SPRITETEXCOORD.zw), as Halo 3's loading screen sparkles do.
        u32 pg = (u32)t->c->interpolators.len;
        if (pg < t->n_regs) {
            u32 v2 = b->t_vec[2];
            t->meta.param_gen = (int)pg;
            u32 fc = input_var(t, t->t_v4, (i32)BI_FragCoord);
            u32 ff = input_var(t, t->t_b, (i32)BI_FrontFacing);
            u32 pcv = input_var(t, v2, (i32)BI_PointCoord);
            name(b, fc, S("gl_FragCoord"));
            name(b, ff, S("gl_FrontFacing"));
            name(b, pcv, S("gl_PointCoord"));
            u32 pos = load(b, t->t_v4, fc);
            u32 sc = sys_vec4(t, Sys_Pixel_Scale);
            u32 fl = ext(b, v2, GLSL_Floor, {op1(b, OpVectorShuffle, v2, {pos, pos, 0, 1})});
            u32 gm = arith(b, OpFMul, v2, fl, op1(b, OpVectorShuffle, v2, {sc, sc, 0, 1}));
            u32 go = op1(b, OpVectorShuffle, v2, {sc, sc, 2, 3});
            u32 g = arith(b, OpFAdd, v2, gm, go);
            if (param_gen_centred(t->p, pg)) {
                // HALO3_RES_SCALE: the host pixel's centre less half a guest pixel (param_gen_centred); VPOS is never
                // negative (its signs carry the face and point flags), so the first host column / row at N > 1 keeps 0
                u32 h = op1(b, OpVectorShuffle, v2, {sc, sc, 0, 1});
                u32 hs = arith(b, OpVectorTimesScalar, v2, h, const_f32(b, 0.5f));
                u32 hh = const_splat(b, 2, 0.5f);
                h = arith(b, OpFSub, v2, hs, hh);
                g = ext(b, v2, GLSL_NMax, {arith(b, OpFAdd, v2, g, h), const_splat(b, 2, 0)});
            }
            if (t->p->guest_grid.sampler_mask != 0) {
                // Only the mask uses the original display grid. Active camo still needs full-resolution VPOS.
                u32 ratio = extract(b, t->t_f, sys_vec4(t, Sys_Ndc_Scale), 3);
                t->mask_pixel_scale = arith(b, OpFMul, t->t_f, extract(b, t->t_f, sc, 0), ratio);
                u32 centre = arith(b, OpVectorTimesScalar, v2, g, ratio);
                u32 d = arith(b, OpFSub, t->t_f, ratio, const_f32(b, 1));
                u32 h5 = const_f32(b, 0.5f);
                u32 shift = arith(b, OpFMul, t->t_f, d, h5);
                centre = arith(b, OpFAdd, v2, centre, op1(b, OpCompositeConstruct, v2, {shift, shift}));
                t->mask_pixel_position = ext(b, v2, GLSL_NMax, {centre, const_splat(b, 2, 0)});
            }
            g = ext(b, v2, GLSL_FAbs, {g});
            u32 gx = bitcast(b, t->t_u, extract(b, t->t_f, g, 0));
            u32 back = op1(b, OpLogicalNot, t->t_b, {load(b, t->t_b, ff)});
            gx = select(b, t->t_u, back, op1(b, OpBitwiseOr, t->t_u, {gx, const_u32(b, 0x80000000)}), gx);
            u32 flags = extract(b, t->t_u, sys_uvec4(t, Sys_Alpha_Test), 2);
            u32 point = op1(b, OpINotEqual, t->t_b,
                            {op1(b, OpBitwiseAnd, t->t_u, {flags, const_u32(b, SYS_FLAG_POINT_PRIMITIVE)}), const_u32(b, 0)});
            u32 gy = bitcast(b, t->t_u, extract(b, t->t_f, g, 1));
            gy = select(b, t->t_u, point, op1(b, OpBitwiseOr, t->t_u, {gy, const_u32(b, 0x80000000)}), gy);
            // gl_PointCoord is undefined for other primitives (selected away); the clamp only guards the [0, 1] range the
            // shaders expect (xenia saturates its interpolated sprite coordinates the same way)
            u32 pc = ext(b, v2, GLSL_NClamp, {load(b, v2, pcv), const_splat(b, 2, 0), const_splat(b, 2, 1)});
            u32 e0 = extract(b, t->t_f, pc, 0);
            u32 z0 = const_f32(b, 0);
            u32 ps = select(b, t->t_f, point, e0, z0);
            u32 e1 = extract(b, t->t_f, pc, 1);
            u32 z1 = const_f32(b, 0);
            u32 pt = select(b, t->t_f, point, e1, z1);
            u32 rp = reg_ptr(t, pg, false);
            store(b, rp, op1(b, OpCompositeConstruct, t->t_v4, {bitcast(b, t->t_f, gx), bitcast(b, t->t_f, gy), ps, pt}));
        }
        break;
    }
    }
}

static u32 alpha_bit(T *t, u32 fn, u32 m) {
    Builder *b = &t->b;
    return op1(b, OpINotEqual, t->t_b, {op1(b, OpBitwiseAnd, t->t_u, {fn, const_u32(b, m)}), const_u32(b, 0)});
}

void stage_outputs(T *t) {
    Builder *b = &t->b;
    switch (t->model) {
    case Model_Vertex: case Model_Tess_Eval: {
        u32 pos = load(b, t->t_v4, t->v_opos);
        u32 sc = sys_vec4(t, Sys_Ndc_Scale);
        u32 of = sys_vec4(t, Sys_Ndc_Offset);
        u32 w = extract(b, t->t_f, pos, 3);
        u32 pm = arith(b, OpFMul, t->t_v4, pos, sc);
        u32 po = arith(b, OpVectorTimesScalar, t->t_v4, of, w);
        u32 p = arith(b, OpFAdd, t->t_v4, pm, po);
        p = op1(b, OpCompositeInsert, t->t_v4, {w, p, 3});
        u32 gp = output_var(t, t->t_v4, (i32)BI_Position);
        decorate(b, gp, Dec_Invariant);
        name(b, gp, S("gl_Position"));
        store(b, gp, p);
        // user clip planes: fixed function on the Xenos (PA_CL_UCP, PA_CL_CLIP_CNTL), here distances from the clip-space
        // position (as Xenia's user_clip_planes); a disabled plane is zero, distance 0, never clipped
        capability(b, 32); // ClipDistance
        u32 cd_t = type_array(b, t->t_f, SYS_CLIP_PLANES);
        u32 cd = output_var(t, cd_t, 3); // ClipDistance
        name(b, cd, S("gl_ClipDistance"));
        u32 pf = type_ptr(b, SC_Output, t->t_f);
        for (u32 i = 0; i < SYS_CLIP_PLANES; i++) {
            if (t->abi6) t->meta.module_meta.system_rows |= 1u << (sys_row(Sys_Clip_Planes) + i);
            u32 pt = type_ptr(b, SC_Uniform, t->t_v4);
            u32 plane = load(b, t->t_v4, access(b, pt, t->u_sys, {const_u32(b, (u32)Sys_Clip_Planes), const_u32(b, i)}));
            u32 dst = access(b, pf, cd, {const_u32(b, i)});
            store(b, dst, op1(b, OpDot, t->t_f, {p, plane}));
        }
        if (t->meta.point_size) {
            u32 ps = output_var(t, t->t_f, (i32)BI_PointSize);
            u32 pt = sys_vec4(t, Sys_Point);
            u32 s = extract(b, t->t_f, load(b, t->t_v4, t->v_opts), 0);
            s = ext(b, t->t_f, GLSL_NClamp, {s, extract(b, t->t_f, pt, 0), extract(b, t->t_f, pt, 1)});
            s = arith(b, OpFDiv, t->t_f, s, extract(b, t->t_f, sys_vec4(t, Sys_Pixel_Scale), 0));
            store(b, ps, s);
        }
        u32 used = 0;
        for (const Interpolator &v : t->c->interpolators) {
            u32 loc = interface_location(v.usage, v.index);
            if ((used & (1u << loc)) != 0 || v.reg >= 16) continue;
            used |= 1u << loc;
            u32 ov = output_var(t, t->t_v4, -1, (i32)loc);
            name(b, ov, tfmt("out_%s%d", decl_usage_name(v.usage), v.index));
            store(b, ov, load(b, t->t_v4, access(b, t->t_pf_v4, t->v_o, {const_u32(b, v.reg)})));
        }
        t->meta.vs_outputs = used;
        break;
    }
    case Model_Fragment: {
        if (t->meta.color_outputs & 1) {
            // alpha test on oC0.a: gated by SpecId 0 (alpha_test_enable, default false) so opaque draws
            // dead-code-eliminate OpDemoteToHelperInvocation and keep hardware Early-Z / Hi-Z
            u32 alpha_test_enable = spec_bool(b, 0, false);
            name(b, alpha_test_enable, S("alpha_test_enable"));
            If at_if = if_begin(b, alpha_test_enable);
            // Xenos CompareFunction bits (1 less, 2 equal, 4 greater), 7 = always
            u32 at = sys_uvec4(t, Sys_Alpha_Test);
            u32 fn = extract(b, t->t_u, at, 0);
            u32 ref = bitcast(b, t->t_f, extract(b, t->t_u, at, 1));
            u32 a = extract(b, t->t_f, load(b, t->t_v4, access(b, t->t_pf_v4, t->v_oc, {const_u32(b, 0)})), 3);
            u32 lt = op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFOrdLessThan, t->t_b, {a, ref}), alpha_bit(t, fn, 1)});
            u32 eq = op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFOrdEqual, t->t_b, {a, ref}), alpha_bit(t, fn, 2)});
            u32 gt = op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFOrdGreaterThan, t->t_b, {a, ref}), alpha_bit(t, fn, 4)});
            u32 pass = op1(b, OpLogicalOr, t->t_b, {op1(b, OpLogicalOr, t->t_b, {lt, eq}), gt});
            u32 always = op1(b, OpIEqual, t->t_b, {fn, const_u32(b, 7)});
            pass = op1(b, OpLogicalOr, t->t_b, {pass, always});
            capability(b, 5379);
            If f = if_begin(b, op1(b, OpLogicalNot, t->t_b, {pass}));
            op0(b, OpDemoteToHelperInvocation);
            if_end(b, f);
            if_end(b, at_if);
        }
        u32 bias = sys_vec4(t, Sys_Color_Exp_Bias);
        for (u32 i = 0; i < 4; i++) {
            if ((t->meta.color_outputs & (1u << i)) == 0) continue;
            u32 ov = output_var(t, t->t_v4, -1, (i32)i);
            name(b, ov, tfmt("oC%d", i));
            u32 c = load(b, t->t_v4, access(b, t->t_pf_v4, t->v_oc, {const_u32(b, i)}));
            store(b, ov, arith(b, OpVectorTimesScalar, t->t_v4, c, extract(b, t->t_f, bias, i)));
        }
        if (t->meta.depth_output) {
            u32 d = output_var(t, t->t_f, (i32)BI_FragDepth);
            name(b, d, S("gl_FragDepth"));
            // clamped: Vulkan leaves FragDepth outside [0, 1] undefined without VK_EXT_depth_range_unrestricted (Xenia)
            u32 dz = extract(b, t->t_f, load(b, t->t_v4, t->v_odepth), 0);
            store(b, d, ext(b, t->t_f, GLSL_NClamp, {dz, const_f32(b, 0), const_f32(b, 1)}));
        }
        break;
    }
    case Model_Compute:
        break;
    }
}

// ---- endian ----

static u32 rot16(Builder *b, u32 ty, int n, u32 x) {
    return op1(b, OpBitwiseOr, ty,
               {op1(b, OpShiftLeftLogical, ty, {x, const_usplat(b, n, 16)}), op1(b, OpShiftRightLogical, ty, {x, const_usplat(b, n, 16)})});
}

static u32 endian_swap(T *t, int n, u32 w, u32 e) {
    Builder *b = &t->b;
    u32 ty = b->t_uvec[n];
    // 8in16
    u32 lo = op1(b, OpShiftLeftLogical, ty, {op1(b, OpBitwiseAnd, ty, {w, const_usplat(b, n, 0x00ff00ff)}), const_usplat(b, n, 8)});
    u32 hi = op1(b, OpBitwiseAnd, ty, {op1(b, OpShiftRightLogical, ty, {w, const_usplat(b, n, 8)}), const_usplat(b, n, 0x00ff00ff)});
    u32 s1 = op1(b, OpBitwiseOr, ty, {lo, hi});
    u32 s2 = rot16(b, ty, n, s1); // 8in32
    u32 s3 = rot16(b, ty, n, w);  // 16in32
    u32 bv = b->t_bvec[n];
    u32 ev = e;
    if (n != 1) {
        u32 parts[4] = {e, e, e, e};
        ev = op1(b, OpCompositeConstruct, b->t_uvec[n], Ids(parts, n));
    }
    u32 r = select(b, ty, op1(b, OpIEqual, bv, {ev, const_usplat(b, n, 1)}), s1, w);
    r = select(b, ty, op1(b, OpIEqual, bv, {ev, const_usplat(b, n, 2)}), s2, r);
    r = select(b, ty, op1(b, OpIEqual, bv, {ev, const_usplat(b, n, 3)}), s3, r);
    return r;
}

// ---- vertex fetch ----

static u32 vf_element(T *t, u32 member, u32 ty, int k) {
    Builder *b = &t->b;
    if (t->abi6) {
        u32 row = 16 + 32 * (member - 1) + (u32)k;
        t->meta.module_meta.vertex_fetch_rows[row >> 5] |= 1u << (row & 31);
    }
    u32 pt = type_ptr(b, SC_Uniform, ty);
    return load(b, ty, access(b, pt, t->u_vf, {const_u32(b, member), const_u32(b, (u32)k)}));
}

// The declaration type's swizzle (VF_SWIZZLE_SHIFT, when VF_HAS_SWIZZLE): the Xbox D3D runtime composes it with the
// vfetch instruction's destination swizzle when it patches the instruction, so the shader sees the fetched value
// through it first (D3DCOLOR: ZYXW, FLOAT3: XYZ1, FLOAT2: XY01). Dynamically uniform per draw.
static u32 vfetch_declaration_swizzle(T *t, u32 val, u32 flags) {
    Builder *b = &t->b;
    u32 has = op1(b, OpINotEqual, t->t_b, {op1(b, OpBitwiseAnd, t->t_u, {flags, const_u32(b, VF_HAS_SWIZZLE)}), const_u32(b, 0)});
    u32 out = local_var(b, t->t_v4);
    store(b, out, val);
    If f = if_begin(b, has); // uniform: the flags are per draw
    u32 comps[4];
    for (u32 k = 0; k < 4; k++) {
        u32 s = op1(b, OpBitFieldUExtract, t->t_u, {flags, const_u32(b, VF_SWIZZLE_SHIFT + 3 * k), const_u32(b, 3)});
        // 0-3: that component, 5: one, 4 / 6 / 7: zero
        u32 picked = op1(b, OpVectorExtractDynamic, t->t_f, {val, op1(b, OpBitwiseAnd, t->t_u, {s, const_u32(b, 3)})});
        u32 is5 = op1(b, OpIEqual, t->t_b, {s, const_u32(b, 5)});
        u32 c1 = const_f32(b, 1);
        u32 c0 = const_f32(b, 0);
        u32 constant = select(b, t->t_f, is5, c1, c0);
        comps[k] = select(b, t->t_f, op1(b, OpULessThan, t->t_b, {s, const_u32(b, 4)}), picked, constant);
    }
    store(b, out, op1(b, OpCompositeConstruct, t->t_v4, {comps[0], comps[1], comps[2], comps[3]}));
    if_end(b, f);
    return load(b, t->t_v4, out);
}

// The stream's endian swap (0 none, 1 8in16, 2 8in32, 3 16in32) under uniform branches, so a draw runs only the swap
// it has: 8in16 and 8in32 swap the bytes of each 16-bit half, 8in32 and 16in32 then swap the halves.
static u32 vfetch_endian(T *t, u32 w, u32 e) {
    Builder *b = &t->b;
    u32 uv4 = b->t_uvec[4];
    u32 v = local_var(b, uv4);
    store(b, v, w);
    u32 bytes = op1(b, OpINotEqual, t->t_b,
                    {op1(b, OpBitwiseAnd, t->t_u, {op1(b, OpIAdd, t->t_u, {e, const_u32(b, 1)}), const_u32(b, 2)}), const_u32(b, 0)});
    If f = if_begin(b, bytes);
    u32 x = load(b, uv4, v);
    u32 lo = op1(b, OpShiftLeftLogical, uv4, {op1(b, OpBitwiseAnd, uv4, {x, const_usplat(b, 4, 0x00ff00ff)}), const_usplat(b, 4, 8)});
    u32 hi = op1(b, OpBitwiseAnd, uv4, {op1(b, OpShiftRightLogical, uv4, {x, const_usplat(b, 4, 8)}), const_usplat(b, 4, 0x00ff00ff)});
    store(b, v, op1(b, OpBitwiseOr, uv4, {lo, hi}));
    if_end(b, f);
    f = if_begin(b, op1(b, OpUGreaterThanEqual, t->t_b, {e, const_u32(b, 2)}));
    x = load(b, uv4, v);
    store(b, v, rot16(b, uv4, 4, x));
    if_end(b, f);
    return load(b, uv4, v);
}

static u32 vf_flag(Builder *b, u32 w, u32 bit) {
    return op1(b, OpINotEqual, b->t_bool, {op1(b, OpBitwiseAnd, b->t_uint, {w, const_u32(b, bit)}), const_u32(b, 0)});
}
static u32 vf_is(Builder *b, u32 mode, u32 m) { return op1(b, OpIEqual, b->t_bool, {mode, const_u32(b, m)}); }

// vec4 xe_vfetch_decode(uvec4 words, uvec4 unpack, vec4 denominator): one helper per module, every vfetch calls it.
// The element's layout comes from the device (XeVertexFetch.unpack / .denominator, xenos.h VF_MODE_*), so every
// format decodes with the same code: each component is a bit field of one of the four words; fixed point is
// normalized by its divisor (signed: clamped to -1, "no zero": (2x + 1) / (2^w - 1)) or kept as an integer, 16-bit
// floats are widened, 32-bit floats are the words; then the exp_adjust scale.
static u32 vfetch_decode_fn(T *t) {
    if (t->fn_vdecode != 0) return t->fn_vdecode;
    Builder *b = &t->b;
    u32 uv4 = b->t_uvec[4], iv4 = b->t_ivec[4], v4 = t->t_v4, bv4 = b->t_bvec[4];
    Helper h = helper_begin(b, v4, {uv4, uv4, v4});
    u32 wv = h.params[0], un = h.params[1], den = h.params[2];
    // The mode and flags are the same for the whole draw: each takes a uniform branch, so a draw runs only its own
    // format's decode instead of every decode and a select.
    u32 res = helper_var(b, v4);
    u32 xv = helper_var(b, v4);
    store(b, res, const_splat(b, 4, 0)); // VF_MODE_ZERO
    u32 layout = extract(b, t->t_u, un, 0);
    u32 widths = extract(b, t->t_u, un, 1);
    u32 mode_flags = extract(b, t->t_u, un, 2);
    u32 raw[4], bit[4], word[4], width[4];
    for (u32 c = 0; c < 4; c++) {
        u32 at = op1(b, OpBitFieldUExtract, t->t_u, {layout, const_u32(b, 8 * c), const_u32(b, 8)});
        bit[c] = op1(b, OpBitwiseAnd, t->t_u, {at, const_u32(b, 31)});
        word[c] = op1(b, OpVectorExtractDynamic, t->t_u, {wv, op1(b, OpShiftRightLogical, t->t_u, {at, const_u32(b, 5)})});
        width[c] = op1(b, OpBitFieldUExtract, t->t_u, {widths, const_u32(b, 8 * c), const_u32(b, 8)});
        raw[c] = op1(b, OpBitFieldUExtract, t->t_u, {word[c], bit[c], width[c]});
    }
    u32 rawv = op1(b, OpCompositeConstruct, uv4, {raw[0], raw[1], raw[2], raw[3]});
    u32 is_signed = vf_flag(b, mode_flags, VF_SIGNED);
    u32 integer = vf_flag(b, mode_flags, VF_INTEGER);
    u32 no_zero = vf_flag(b, mode_flags, VF_NO_ZERO);
    u32 mode = op1(b, OpBitFieldUExtract, t->t_u, {mode_flags, const_u32(b, VF_MODE_SHIFT), const_u32(b, 2)});
    If_Else f_half = if_else_begin(b, vf_is(b, mode, VF_MODE_HALF));
    {
        u32 half[4];
        for (int c = 0; c < 4; c++) half[c] = extract(b, t->t_f, ext(b, b->t_vec[2], GLSL_UnpackHalf2x16, {raw[c]}), 0);
        store(b, res, op1(b, OpCompositeConstruct, v4, {half[0], half[1], half[2], half[3]}));
    }
    if_else_middle(b, f_half);
    If_Else f_float = if_else_begin(b, vf_is(b, mode, VF_MODE_FLOAT));
    store(b, res, bitcast(b, v4, rawv));
    if_else_middle(b, f_float);
    If f_fixed = if_begin(b, vf_is(b, mode, VF_MODE_PACKED));
    {
        // fixed point
        If_Else f_signed = if_else_begin(b, is_signed);
        u32 sx[4];
        for (int c = 0; c < 4; c++) sx[c] = op1(b, OpBitFieldSExtract, t->t_i, {bitcast(b, t->t_i, word[c]), bit[c], width[c]});
        store(b, xv, op1(b, OpConvertSToF, v4, {op1(b, OpCompositeConstruct, iv4, {sx[0], sx[1], sx[2], sx[3]})}));
        if_else_middle(b, f_signed);
        store(b, xv, op1(b, OpConvertUToF, v4, {rawv}));
        if_else_end(b, f_signed);
        If f_no_zero = if_begin(b, no_zero);
        {
            u32 l = load(b, v4, xv);
            u32 c2 = const_splat(b, 4, 2);
            u32 m = arith(b, OpFMul, v4, l, c2);
            u32 c1 = const_splat(b, 4, 1);
            store(b, xv, arith(b, OpFAdd, v4, m, c1));
        }
        if_end(b, f_no_zero);
        If f_norm = if_begin(b, op1(b, OpLogicalNot, t->t_b, {integer}));
        u32 q = arith(b, OpFDiv, v4, load(b, v4, xv), den);
        u32 clamped = op1(b, OpLogicalAnd, t->t_b, {is_signed, op1(b, OpLogicalNot, t->t_b, {no_zero})});
        u32 cv = op1(b, OpCompositeConstruct, bv4, {clamped, clamped, clamped, clamped});
        u32 mx = ext(b, v4, GLSL_FMax, {q, const_splat(b, 4, -1)});
        store(b, xv, select(b, v4, cv, mx, q));
        if_end(b, f_norm);
        u32 has = op1(b, OpINotEqual, bv4, {op1(b, OpCompositeConstruct, uv4, {width[0], width[1], width[2], width[3]}), const_usplat(b, 4, 0)});
        u32 l = load(b, v4, xv);
        u32 z = const_splat(b, 4, 0);
        store(b, res, select(b, v4, has, l, z));
    }
    if_end(b, f_fixed);
    if_else_end(b, f_float);
    if_else_end(b, f_half);
    u32 l = load(b, v4, res);
    u32 sc = bitcast(b, t->t_f, extract(b, t->t_u, un, 3));
    u32 val = arith(b, OpVectorTimesScalar, v4, l, sc);
    op0(b, OpReturnValue, {val});
    b->block_open = false;
    helper_end(b, &h);
    t->fn_vdecode = h.id;
    return h.id;
}

void emit_vfetch(T *t, Instr *in) {
    Builder *b = &t->b;
    if (t->u_vf == 0) return;
    Vertex_Fetch *f = &in->vf;
    Vertex_Fetch *full = &in->vf_full;
    // the vertex element the D3D runtime patches into this vfetch
    int k = -1;
    for (isize i = 0; i < t->c->vertex_elements.len; i++)
        if (t->c->vertex_elements[i].address == in->address) k = (int)i;
    if (k < 0) k = 31; // not in the patch list: element 31 (left unbound = zeros unless the device fills it)
    if (t->abi6 && k >= 32) {
        t->err = S("vertex element outside XeVertexFetch");
        return;
    }
    t->meta.vertex_elements = tmax(t->meta.vertex_elements, k + 1);
    u32 uv4 = b->t_uvec[4];
    u32 el = vf_element(t, 1, uv4, k);
    u32 stream = op1(b, OpBitwiseAnd, t->t_u, {extract(b, t->t_u, el, 0), const_u32(b, 15)});
    if (t->abi6) t->meta.module_meta.vertex_fetch_rows[0] |= 0xffff; // Any of the 16 stream descriptors.
    u32 spt = type_ptr(b, SC_Uniform, uv4);
    u32 st = load(b, uv4, access(b, spt, t->u_vf, {const_u32(b, 0), stream}));
    u32 offset = extract(b, t->t_u, el, 1);
    u32 flags = extract(b, t->t_u, el, 3);
    u32 size = extract(b, t->t_u, st, 2);
    u32 sw = extract(b, t->t_u, st, 3);
    u32 stride = op1(b, OpBitwiseAnd, t->t_u, {sw, const_u32(b, 0xffff)});
    u32 endian = op1(b, OpBitFieldUExtract, t->t_u, {sw, const_u32(b, 16), const_u32(b, 2)});
    // index from the source register
    u32 src = load(b, t->t_v4, reg_ptr(t, full->src_reg, full->src_rel));
    u32 fi = extract(b, t->t_f, src, full->src_swz);
    if (full->index_rounded) fi = arith(b, OpFAdd, t->t_f, fi, const_f32(b, 0.5f));
    u32 idx = op1(b, OpConvertFToS, t->t_i, {ext(b, t->t_f, GLSL_Floor, {fi})});
    u32 byte_addr = op1(b, OpIAdd, t->t_i, {op1(b, OpIMul, t->t_i, {idx, bitcast(b, t->t_i, stride)}), bitcast(b, t->t_i, offset)});
    u32 nonneg = op1(b, OpSGreaterThanEqual, t->t_b, {idx, const_i32(b, 0)});
    u32 ba = bitcast(b, t->t_u, byte_addr);
    // ABI 7: stream.x is the byte offset of vertex 0 in set 2's streams[stream] (a multiple of 4)
    u32 ptr = 0, first_word = 0;
    if (t->views) {
        first_word = op1(b, OpShiftRightLogical, t->t_u, {extract(b, t->t_u, st, 0), const_u32(b, 2)});
    } else {
        ptr = bitcast(b, t->t_words_ptr, op1(b, OpCompositeConstruct, b->t_uvec[2], {extract(b, t->t_u, st, 0), extract(b, t->t_u, st, 1)}));
    }
    // Only the words the element's format reads are loaded: 1 + the highest word index of a component it has (0 for
    // no element). The count is the same for the whole draw, so the branches below are uniform.
    u32 un = vf_element(t, 2, uv4, k);
    u32 layout = extract(b, t->t_u, un, 0);
    u32 widths = extract(b, t->t_u, un, 1);
    u32 nw = const_u32(b, 0);
    for (u32 c = 0; c < 4; c++) {
        u32 has_c = op1(b, OpINotEqual, t->t_b,
                        {op1(b, OpBitFieldUExtract, t->t_u, {widths, const_u32(b, 8 * c), const_u32(b, 8)}), const_u32(b, 0)});
        u32 need = op1(b, OpIAdd, t->t_u,
                       {op1(b, OpBitFieldUExtract, t->t_u, {layout, const_u32(b, 8 * c + 5), const_u32(b, 3)}), const_u32(b, 1)});
        nw = ext(b, t->t_u, GLSL_UMax, {nw, select(b, t->t_u, has_c, need, const_u32(b, 0))});
    }
    u32 words = local_var(b, uv4);
    store(b, words, const_usplat(b, 4, 0));
    for (u32 j = 0; j < 4; j++) {
        If f_j = if_begin(b, op1(b, OpUGreaterThan, t->t_b, {nw, const_u32(b, j)}));
        u32 end_ = op1(b, OpIAdd, t->t_u, {ba, const_u32(b, 4 * (j + 1))});
        u32 ok = op1(b, OpLogicalAnd, t->t_b, {nonneg, op1(b, OpULessThanEqual, t->t_b, {end_, size})});
        u32 wi = op1(b, OpIAdd, t->t_u, {op1(b, OpShiftRightLogical, t->t_u, {ba, const_u32(b, 2)}), const_u32(b, j)});
        wi = select(b, t->t_u, ok, wi, const_u32(b, 0));
        u32 w;
        if (t->views) {
            u32 p = access(b, t->t_sb_word, t->v_streams, {stream, const_u32(b, 0), op1(b, OpIAdd, t->t_u, {first_word, wi})});
            w = load(b, t->t_u, p);
        } else {
            u32 p = access(b, t->t_word_ptr, ptr, {const_u32(b, 0), wi});
            w = op1(b, OpLoad, t->t_u, {p, 2, 4}); // Aligned 4
        }
        u32 fpt = type_ptr(b, SC_Function, t->t_u);
        u32 dst = access(b, fpt, words, {const_u32(b, j)});
        store(b, dst, select(b, t->t_u, ok, w, const_u32(b, 0)));
        if_end(b, f_j);
    }
    u32 wv = vfetch_endian(t, load(b, uv4, words), endian);
    u32 fn = vfetch_decode_fn(t);
    u32 el3 = vf_element(t, 3, t->t_v4, k);
    u32 val = call(b, t->t_v4, fn, {wv, un, el3});
    val = vfetch_declaration_swizzle(t, val, flags);
    store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, val);
}

// ---- texture fetch ----

static u32 image_type(T *t, u32 kind) {
    static const u32 dims[4] = {1, 2, 3, 1}; // SPIR-V Dim 2D, 3D, Cube, 2D (arrayed)
    return type_get(&t->b, OpTypeImage, {t->t_f, dims[kind], 0, kind == TEX_STACKED ? 1u : 0u, 0, 1, 0});
}

static u32 bindless_declare(T *t, u32 binding, u32 ty, const char *var_name) {
    Builder *b = &t->b;
    u32 v = global_var(b, SC_UniformConstant, type_get(b, OpTypeRuntimeArray, {ty}));
    decorate(b, v, Dec_DescriptorSet, {SET_TEXTURES});
    decorate(b, v, Dec_Binding, {binding});
    name(b, v, S(var_name));
    t->interface.push(v);
    return v;
}

void declare_bindless(T *t) {
    Builder *b = &t->b;
    capability(b, 29);   // SampledImageArrayDynamicIndexing
    capability(b, 5302); // RuntimeDescriptorArray (SPIR-V 1.5)
    static const char *const names[4] = {"xe_images_2d", "xe_images_3d", "xe_images_cube", "xe_images_2d_array"};
    for (u32 kind = 0; kind < 4; kind++) {
        t->t_img[kind] = image_type(t, kind);
        t->bindless_images[kind] = bindless_declare(t, kind, t->t_img[kind], names[kind]);
    }
    t->t_smp = type_get(b, OpTypeSampler);
    t->bindless_samplers = bindless_declare(t, BINDLESS_SAMPLER, t->t_smp, "xe_samplers");
}

static u32 bindless_descriptor(T *t, u32 ty, u32 var, Push_Member table, u32 *offset_id) {
    Builder *b = &t->b;
    // Reserve a constant ID on first use. Its value is set once all samples have been emitted.
    if (*offset_id == 0) *offset_id = id(b);
    u32 table_offset = stage_table_offset(t, table);
    u32 offset = op1(b, OpIAdd, t->t_u, {table_offset, *offset_id});
    u32 slot = arena_load(t, offset, t->t_u, t->t_word_ptr, 4);
    return access(b, type_ptr(b, SC_UniformConstant, ty), var, {slot});
}

static void assign_offsets(Builder *b, const u32 *offsets, isize n, Array<u32> *keys) {
    for (isize key = 0; key < n; key++) {
        u32 offset_id = offsets[key];
        if (offset_id == 0) continue;
        emit(&b->globals, OpConstant, {b->t_uint, offset_id, 4 * (u32)keys->len});
        keys->push((u32)key);
    }
}

void assign_bindless_offsets(T *t) {
    assign_offsets(&t->b, t->image_offsets, IMAGE_KEY_LIMIT, &t->meta.image_keys);
    assign_offsets(&t->b, t->sampler_offsets, SAMPLER_KEY_LIMIT, &t->meta.sampler_keys);
}

static u32 texture_var(T *t, u32 fetch, u32 kind) {
    Builder *b = &t->b;
    u32 key = fetch | kind << 8;
    if (u32 *v = t->tex.find(key)) return *v;
    if (t->t_img[kind] == 0) t->t_img[kind] = image_type(t, kind);
    u32 v = global_var(b, SC_UniformConstant, t->t_img[kind]);
    static const u32 bases[4] = {BINDING_TEX_2D, BINDING_TEX_3D, BINDING_TEX_CUBE, BINDING_TEX_STACKED};
    decorate(b, v, Dec_DescriptorSet, {SET_TEXTURES});
    decorate(b, v, Dec_Binding, {bases[kind] + fetch});
    static const char *const dn[4] = {"2d", "3d", "cube", "stacked"};
    name(b, v, tfmt("tf%d_%s", fetch, dn[kind]));
    t->interface.push(v);
    t->tex.set(key, v);
    return v;
}

static u32 sampler_var(T *t, u32 fetch, u32 variant) {
    Builder *b = &t->b;
    u32 key = fetch | variant << 8;
    if (u32 *v = t->smp.find(key)) return *v;
    if (t->t_smp == 0) t->t_smp = type_get(b, OpTypeSampler);
    u32 v = global_var(b, SC_UniformConstant, t->t_smp);
    decorate(b, v, Dec_DescriptorSet, {SET_TEXTURES});
    decorate(b, v, Dec_Binding, {BINDING_SAMPLER + SAMPLER_VARIANT_STRIDE * variant + fetch});
    name(b, v, tfmt("tf%d_sampler%d", fetch, variant));
    t->interface.push(v);
    t->smp.set(key, v);
    return v;
}

// the instruction's filter overrides -> sampler variant (xenos.h Sampler_Variant)
u32 sampler_variant(const Texture_Fetch *f) {
    if (f->mag_filter == 0 && f->min_filter == 0)
        return (f->mip_filter == 0 || f->aniso_filter == 0) ? (u32)Sampler_Point_Mip_Point : (u32)Sampler_Point;
    if (f->mag_filter == 1 && f->min_filter == 1)
        return f->mip_filter == 1 ? (u32)Sampler_Linear_Mip_Linear : (u32)Sampler_Linear;
    // Xenia: anisotropy is off for a fetch without a computed LOD, or one that overrides it off
    if (!f->use_comp_lod || f->aniso_filter == 0) return (u32)Sampler_No_Aniso;
    return (u32)Sampler_Fetch_Constant;
}

// field + 1 as float (fetch constant sizes are stored minus one)
static u32 ux1(T *t, u32 w, u32 off, u32 n) {
    Builder *b = &t->b;
    u32 v = op1(b, OpIAdd, t->t_u, {op1(b, OpBitFieldUExtract, t->t_u, {w, const_u32(b, off), const_u32(b, n)}), const_u32(b, 1)});
    return op1(b, OpConvertUToF, t->t_f, {v});
}

struct V3 {
    u32 v[3];
};

// guest texture size (texels) for an image kind from fetch constant dword 2 (stored minus one)
static V3 fetch_sizes(T *t, u32 fc, u32 kind) {
    Builder *b = &t->b;
    u32 d2 = ubo_dword(t, t->u_fetch, 0, fc * 6 + 2);
    V3 s;
    switch (kind) {
    case TEX_3D:
        s.v[0] = ux1(t, d2, 0, 11);
        s.v[1] = ux1(t, d2, 11, 11);
        s.v[2] = ux1(t, d2, 22, 10);
        break;
    case TEX_STACKED:
        s.v[0] = ux1(t, d2, 0, 13);
        s.v[1] = ux1(t, d2, 13, 13);
        s.v[2] = ux1(t, d2, 26, 6);
        break;
    default:
        s.v[0] = ux1(t, d2, 0, 13);
        s.v[1] = ux1(t, d2, 13, 13);
        s.v[2] = const_f32(b, 1);
        break;
    }
    return s;
}

// Normalize the guest coordinates and apply the instruction's offsets in guest texels.
static V3 fetch_coords(T *t, const Texture_Fetch *f, V3 c, V3 sizes, int n) {
    Builder *b = &t->b;
    V3 out = c;
    const i32 offs[3] = {f->offset_x, f->offset_y, f->offset_z};
    float epsilon = TEXEL_EPSILON;
    if (f->dimension == 1 && f->unnormalized && f->mag_filter == 0 && f->min_filter == 0) {
        // A point fetch at integer VPOS belongs to the texel starting there. At 3840 wide,
        // 1.5/1024 texel can round back across that boundary in the normalized sampler,
        // reading the wall's G-buffer at the weapon edge. Use one 8-bit subtexel step.
        epsilon = 1.0f / 256;
    }
    for (int k = 0; k < n; k++) {
        if (f->unnormalized) out.v[k] = arith(b, OpFDiv, t->t_f, out.v[k], sizes.v[k]);
        float o = (float)offs[k] * 0.5f + epsilon;
        out.v[k] = arith(b, OpFAdd, t->t_f, out.v[k], arith(b, OpFDiv, t->t_f, const_f32(b, o), sizes.v[k]));
    }
    return out;
}

// Cortana's scanline_map is an affine function of guest VPOS. Recreate the samples
// the original raster took, then interpolate the mask alone across the HD geometry.
// Gradients cover one guest pixel so all four samples read the original mip level.
static u32 sample_guest_grid(T *t, u32 si, u32 uv, u32 lod) {
    Builder *b = &t->b;
    u32 v2 = b->t_vec[2];
    u32 phase = ext(b, v2, GLSL_Fract, {t->mask_pixel_position});
    u32 fx = extract(b, t->t_f, phase, 0);
    u32 fy = extract(b, t->t_f, phase, 1);
    u32 scale = t->mask_pixel_scale;
    u32 ddx = op1(b, OpDPdx, v2, {uv});
    u32 sx = op1(b, OpCompositeConstruct, v2, {scale, scale});
    u32 dx = arith(b, OpFDiv, v2, ddx, sx);
    u32 ddy = op1(b, OpDPdy, v2, {uv});
    u32 sy = op1(b, OpCompositeConstruct, v2, {scale, scale});
    u32 dy = arith(b, OpFDiv, v2, ddy, sy);
    u32 corner_x = arith(b, OpFSub, v2, uv, arith(b, OpVectorTimesScalar, v2, dx, fx));
    u32 corner = arith(b, OpFSub, v2, corner_x, arith(b, OpVectorTimesScalar, v2, dy, fy));
    u32 upper = arith(b, OpFAdd, v2, corner, dy);
    u32 bias = ext(b, t->t_f, GLSL_Exp2, {lod});
    u32 gx = arith(b, OpVectorTimesScalar, v2, dx, bias);
    u32 gy = arith(b, OpVectorTimesScalar, v2, dy, bias);
    u32 points[4];
    points[0] = corner;
    points[1] = arith(b, OpFAdd, v2, corner, dx);
    points[2] = upper;
    points[3] = arith(b, OpFAdd, v2, upper, dx);
    u32 samples[4];
    for (int i = 0; i < 4; i++) samples[i] = op1(b, OpImageSampleExplicitLod, t->t_v4, {si, points[i], 0x4, gx, gy});
    u32 wx = splat4(t, fx);
    u32 wy = splat4(t, fy);
    u32 row0 = ext(b, t->t_v4, GLSL_FMix, {samples[0], samples[1], wx});
    u32 row1 = ext(b, t->t_v4, GLSL_FMix, {samples[2], samples[3], wx});
    return ext(b, t->t_v4, GLSL_FMix, {row0, row1, wy});
}

static u32 sample(T *t, const Texture_Fetch *f, u32 kind, u32 coord) {
    Builder *b = &t->b;
    u32 fc = f->const_index;
    u32 variant = sampler_variant(f);
    bool found = false;
    for (const Texture_Use &u : t->meta.textures)
        if (u.fetch == fc && u.dim == kind && u.sampler == variant) found = true;
    if (!found) t->meta.textures.push(Texture_Use{fc, kind, variant});
    u32 iv, sv;
    if (t->abi6) {
        iv = bindless_descriptor(t, t->t_img[kind], t->bindless_images[kind], Push_VS_Tex_Table, &t->image_offsets[(kind << 5) | fc]);
        sv = bindless_descriptor(t, t->t_smp, t->bindless_samplers, Push_VS_Samp_Table, &t->sampler_offsets[(variant << 5) | fc]);
    } else {
        iv = texture_var(t, fc, kind);
        sv = sampler_var(t, fc, variant);
    }
    u32 sit = type_get(b, OpTypeSampledImage, {t->t_img[kind]});
    u32 si = op1(b, OpSampledImage, sit, {load(b, t->t_img[kind], iv), load(b, t->t_smp, sv)});
    bool frag = t->model == Model_Fragment;
    // LOD: instruction LODBias (+ register LOD); the fetch constant's LOD bias is the host sampler's mipLodBias
    // (Vulkan adds it to implicit and explicit LODs alike)
    float bias = (float)f->lod_bias / 16;
    u32 lod = const_f32(b, bias);
    if (f->use_reg_lod) lod = arith(b, OpFAdd, t->t_f, load(b, t->t_f, t->v_lod), lod);
    if (f->use_comp_lod && f->use_reg_gradients) {
        // register gradients (setGradientH/V), scaled by 2^(bias + register LOD) as Xenia does
        int gn = kind == TEX_2D || kind == TEX_STACKED ? 2 : 3;
        u32 scale = ext(b, t->t_f, GLSL_Exp2, {lod});
        u32 gh = arith(b, OpVectorTimesScalar, b->t_vec[3], load(b, b->t_vec[3], t->v_grad_h), scale);
        u32 gv = arith(b, OpVectorTimesScalar, b->t_vec[3], load(b, b->t_vec[3], t->v_grad_v), scale);
        if (gn == 2) {
            gh = op1(b, OpVectorShuffle, b->t_vec[2], {gh, gh, 0, 1});
            gv = op1(b, OpVectorShuffle, b->t_vec[2], {gv, gv, 0, 1});
        }
        return op1(b, OpImageSampleExplicitLod, t->t_v4, {si, coord, 0x4, gh, gv});
    }
    if (frag && f->use_comp_lod) {
        if (kind == TEX_2D && t->mask_pixel_position != 0 && (t->p->guest_grid.sampler_mask & (1u << fc)) != 0)
            return sample_guest_grid(t, si, coord, lod);
        if (f->use_reg_lod || bias != 0) return op1(b, OpImageSampleImplicitLod, t->t_v4, {si, coord, 0x1, lod});
        return op1(b, OpImageSampleImplicitLod, t->t_v4, {si, coord});
    }
    if (frag && kind == TEX_CUBE) {
        // Halo 3 PC MCC (environment_mapping.fx): bias explicit-LOD cubemap fetches by screen-space
        // derivative of the normalized direction to eliminate 1px bevel/silhouette rim aliasing.
        u32 ff = t->t_f;
        u32 v3 = b->t_vec[3];
        u32 dir = ext(b, v3, GLSL_Normalize, {coord});
        u32 gx = ext(b, ff, GLSL_Length, {op1(b, OpDPdx, v3, {dir})});
        u32 gy = ext(b, ff, GLSL_Length, {op1(b, OpDPdy, v3, {dir})});
        u32 gmax = ext(b, ff, GLSL_NMax, {gx, gy});
        u32 c6 = const_f32(b, 6.0f);
        u32 sq = ext(b, ff, GLSL_Sqrt, {gmax});
        u32 m = arith(b, OpFMul, ff, c6, sq);
        u32 c06 = const_f32(b, (float)0.6);
        u32 base_lod = arith(b, OpFSub, ff, m, c06);
        lod = ext(b, ff, GLSL_NMax, {lod, base_lod});
    }
    return op1(b, OpImageSampleExplicitLod, t->t_v4, {si, coord, 0x2, lod});
}

// whether the volume filter is linear: a SPIR-V bool, and whether it is point regardless of the fetch constant
static u32 vol_linear(T *t, u32 fc, u32 filter, u32 bit, bool *static_point) {
    Builder *b = &t->b;
    switch (filter) {
    case 1:
        *static_point = false;
        return const_bool(b, true);
    case 3: {
        u32 d4 = ubo_dword(t, t->u_fetch, 0, fc * 6 + 4);
        *static_point = false;
        return op1(b, OpINotEqual, t->t_b, {op1(b, OpBitwiseAnd, t->t_u, {d4, const_u32(b, 1u << bit)}), const_u32(b, 0)});
    }
    }
    *static_point = true;
    return const_bool(b, false);
}

// wrap: l mod depth (floored); otherwise as is, the sampler clamping it to 0 .. depth - 1
static u32 stacked_layer(T *t, u32 l, u32 depth, u32 wrap) {
    Builder *b = &t->b;
    u32 m = arith(b, OpFSub, t->t_f, l,
                  arith(b, OpFMul, t->t_f, depth, ext(b, t->t_f, GLSL_Floor, {arith(b, OpFDiv, t->t_f, l, depth)})));
    return select(b, t->t_f, wrap, m, l);
}

// A tfetch3D of stacked 2D layers (normalized coordinates c, layer count `depth`). The layers are addressed as the
// slices of a 3D texture, not as Vulkan array layers: the layer coordinate is z * depth, filtered between layers by
// the volume filter — the instruction's VolMag/VolMinFilter (0 point, 1 linear) or, when it defers (3), the fetch
// constant's (dword 4 bits 0 / 1, which Xbox D3D sets from MAGFILTER / MINFILTER, or MAGFILTERZ / MINFILTERZ with
// SEPARATEZFILTERENABLE) — point taking the layer floor(z * depth), linear lerping the layers on either side of
// z * depth - 0.5 by its fraction (Xenia's stacked fetch; Halo 3's water vertex shader samples its 16-layer wave
// displacement array with the time as z). The minification filter applies where the layer coordinate changes by more
// than one layer per pixel (computed gradients only: a fetch without them magnifies). Layer indices follow the fetch
// constant's ClampZ (dword 0 bits 16-18): wrap repeats them (the wave animation's last layer blends into its first);
// the other modes clamp to the first / last layer.
static u32 sample_stacked(T *t, const Texture_Fetch *f, V3 c, u32 depth) {
    Builder *b = &t->b;
    u32 ff = t->t_f;
    u32 fc = f->const_index;
    bool gradients = t->model == Model_Fragment && f->use_comp_lod;
    bool mag_point;
    u32 mag = vol_linear(t, fc, f->vol_mag_filter, 0, &mag_point);
    u32 linear = mag;
    bool static_point = mag_point;
    if (gradients && (f->vol_min_filter != f->vol_mag_filter || f->vol_mag_filter == 3)) { // the filters may differ
        bool min_point;
        u32 mn = vol_linear(t, fc, f->vol_min_filter, 1, &min_point);
        // layers per pixel: the larger screen-space change of the layer coordinate
        u32 gz_h, gz_v;
        if (f->use_reg_gradients) {
            gz_h = extract(b, ff, load(b, b->t_vec[3], t->v_grad_h), 2);
            gz_v = extract(b, ff, load(b, b->t_vec[3], t->v_grad_v), 2);
        } else {
            gz_h = op1(b, OpDPdx, ff, {c.v[2]});
            gz_v = op1(b, OpDPdy, ff, {c.v[2]});
        }
        u32 g = ext(b, ff, GLSL_NMax, {ext(b, ff, GLSL_FAbs, {gz_h}), ext(b, ff, GLSL_FAbs, {gz_v})});
        if (f->use_reg_gradients && f->unnormalized) g = arith(b, OpFDiv, ff, g, depth);
        u32 minifying = op1(b, OpFOrdGreaterThan, t->t_b, {arith(b, OpFMul, ff, g, depth), const_f32(b, 1)}); // NaN magnifies
        linear = select(b, t->t_b, minifying, mn, mag);
        static_point = mag_point && min_point;
    }
    u32 z = arith(b, OpFMul, ff, c.v[2], depth);
    if (!static_point) z = select(b, ff, linear, arith(b, OpFSub, ff, z, const_f32(b, 0.5f)), z);
    u32 l0 = ext(b, ff, GLSL_Floor, {z});
    u32 d0 = ubo_dword(t, t->u_fetch, 0, fc * 6 + 0);
    u32 wrap = op1(b, OpIEqual, t->t_b, {op1(b, OpBitFieldUExtract, t->t_u, {d0, const_u32(b, 16), const_u32(b, 3)}), const_u32(b, 0)});
    u32 s0 = sample(t, f, TEX_STACKED, op1(b, OpCompositeConstruct, b->t_vec[3], {c.v[0], c.v[1], stacked_layer(t, l0, depth, wrap)}));
    if (static_point) return s0;
    u32 l1 = arith(b, OpFAdd, ff, l0, const_f32(b, 1));
    u32 s1 = sample(t, f, TEX_STACKED, op1(b, OpCompositeConstruct, b->t_vec[3], {c.v[0], c.v[1], stacked_layer(t, l1, depth, wrap)}));
    u32 zl = arith(b, OpFSub, ff, z, l0);
    u32 c0 = const_f32(b, 0);
    u32 frac = select(b, ff, linear, zl, c0);
    return arith(b, OpFAdd, t->t_v4, s0, arith(b, OpVectorTimesScalar, t->t_v4, arith(b, OpFSub, t->t_v4, s1, s0), frac));
}

static u32 pwl_k(Builder *b, float v) { return const_splat(b, 4, v); }

// The Xenos piecewise-linear degamma of a GPUSIGN_GAMMA fetch (Xenia PWLGammaToLinear: codes 0-63 slope 1/4, 64-95
// slope 1/2, 96-191 slope 1, 192-255 slope 2, in 10-bit units), componentwise on a vec4.
static u32 pwl_gamma_to_linear(T *t, u32 gamma) {
    Builder *b = &t->b;
    u32 v4 = t->t_v4, bv = b->t_bvec[4];
    u32 g = ext(b, v4, GLSL_NClamp, {gamma, pwl_k(b, 0), pwl_k(b, 1)}); // saturated, NaN to 0
    u32 ge3 = op1(b, OpFOrdGreaterThanEqual, bv, {g, pwl_k(b, (float)(192.0 / 255.0))});
    u32 a = pwl_k(b, 8.0f / 1024.0f), c = pwl_k(b, 4.0f / 1024.0f);
    u32 scale32 = select(b, v4, ge3, a, c);
    a = pwl_k(b, -1024);
    c = pwl_k(b, -256);
    u32 offset32 = select(b, v4, ge3, a, c);
    u32 ge1 = op1(b, OpFOrdGreaterThanEqual, bv, {g, pwl_k(b, (float)(64.0 / 255.0))});
    a = pwl_k(b, 2.0f / 1024.0f);
    c = pwl_k(b, 1.0f / 1024.0f);
    u32 scale10 = select(b, v4, ge1, a, c);
    a = pwl_k(b, -64);
    c = pwl_k(b, 0);
    u32 offset10 = select(b, v4, ge1, a, c);
    u32 ge2 = op1(b, OpFOrdGreaterThanEqual, bv, {g, pwl_k(b, (float)(96.0 / 255.0))});
    u32 scale = select(b, v4, ge2, scale32, scale10);
    u32 offset = select(b, v4, ge2, offset32, offset10);
    // linear = gamma * (255 * 1024) * scale + offset; linear += trunc(linear * scale); linear /= 1023
    u32 lin = arith(b, OpFAdd, v4, arith(b, OpFMul, v4, arith(b, OpVectorTimesScalar, v4, g, const_f32(b, 255.0f * 1024.0f)), scale), offset);
    lin = arith(b, OpFAdd, v4, lin, ext(b, v4, GLSL_Trunc, {arith(b, OpFMul, v4, lin, scale)}));
    return arith(b, OpVectorTimesScalar, v4, lin, const_f32(b, (float)(1.0 / 1023.0)));
}

// GPUSIGN_GAMMA per result component (Xenia SwizzleSigns): component c is degammaed when the channel the fetch
// constant's swizzle selects for it is a gamma channel. The device derives that mask from the fetch constant
// (XeFetch.derived[n].x bit c; xe_fetch_derived in xenos_spirv_abi.h), the same for every fetch of the draw.
static u32 fetch_gamma(T *t, u32 fc, u32 r) {
    Builder *b = &t->b;
    u32 uv4 = b->t_uvec[4];
    u32 m = ubo_dword(t, t->u_fetch, 1, fc * 4 + 0);
    u32 bits = op1(b, OpBitwiseAnd, uv4,
                   {op1(b, OpCompositeConstruct, uv4, {m, m, m, m}),
                    const_composite(b, uv4, {const_u32(b, 1), const_u32(b, 2), const_u32(b, 4), const_u32(b, 8)})});
    u32 mask = op1(b, OpINotEqual, b->t_bvec[4], {bits, const_usplat(b, 4, 0)});
    return select(b, t->t_v4, mask, pwl_gamma_to_linear(t, r), r);
}

// getWeights: bilinear lerp factors fract(coord * size + offset - 0.5) (Xenia: the 0.5 is folded into the offsets)
static u32 weights(T *t, const Texture_Fetch *f, V3 c, V3 sizes, int n) {
    Builder *b = &t->b;
    const i32 offs[3] = {f->offset_x, f->offset_y, f->offset_z};
    u32 w[3];
    w[0] = const_f32(b, 0);
    w[1] = const_f32(b, 0);
    w[2] = const_f32(b, 0);
    for (int k = 0; k < n; k++) {
        u32 texel = f->unnormalized ? c.v[k] : arith(b, OpFMul, t->t_f, c.v[k], sizes.v[k]);
        float o = (float)offs[k] * 0.5f + TEXEL_EPSILON - 0.5f;
        w[k] = ext(b, t->t_f, GLSL_Fract, {arith(b, OpFAdd, t->t_f, texel, const_f32(b, o))});
    }
    return op1(b, OpCompositeConstruct, t->t_v4, {w[0], w[1], w[2], const_f32(b, 0)});
}

void emit_tfetch(T *t, Instr *in) {
    Builder *b = &t->b;
    Texture_Fetch *f = &in->tf;
    u32 src = load(b, t->t_v4, reg_ptr(t, f->src_reg, f->src_rel));
    u32 cx = extract(b, t->t_f, src, f->src_swz & 3);
    u32 cy = extract(b, t->t_f, src, (f->src_swz >> 2) & 3);
    u32 cz = extract(b, t->t_f, src, (f->src_swz >> 4) & 3);
    u32 zf = const_f32(b, 0);
    bool frag = t->model == Model_Fragment;
    switch (f->op) {
    case Fetch_Set_Tex_Lod:
        store(b, t->v_lod, cx);
        return;
    case Fetch_Set_Grad_H: case Fetch_Set_Grad_V:
        store(b, f->op == Fetch_Set_Grad_H ? t->v_grad_h : t->v_grad_v, op1(b, OpCompositeConstruct, b->t_vec[3], {cx, cy, cz}));
        return;
    case Fetch_Get_Gradients: {
        u32 r;
        if (frag) {
            r = op1(b, OpCompositeConstruct, t->t_v4,
                    {op1(b, OpDPdx, t->t_f, {cx}), op1(b, OpDPdy, t->t_f, {cx}), op1(b, OpDPdx, t->t_f, {cy}), op1(b, OpDPdy, t->t_f, {cy})});
        } else {
            r = const_splat(b, 4, 0);
        }
        store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, r);
        return;
    }
    case Fetch_Texture_Fetch: case Fetch_Get_Weights:
        break;
    default:
        store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, const_splat(b, 4, 0));
        return;
    }
    u32 dim = 0;
    if (f->dimension == 2) dim = 1;
    else if (f->dimension == 3) dim = 2;
    // guest texture size from the fetch constant (dword 2)
    u32 fc = f->const_index;
    V3 coords = {{cx, cy, cz}};
    u32 r = 0;
    switch (dim) {
    case 2: {
        if (f->op == Fetch_Get_Weights) {
            store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, const_splat(b, 4, 0)); // cube lerp factors: unused by Halo 3
            return;
        }
        // cube: SC / TC in 1..2 and the face index (cube ALU instruction output) back to a direction (Xenia)
        u32 ff = t->t_f;
        u32 sm = arith(b, OpFMul, ff, cx, const_f32(b, 2));
        u32 c3 = const_f32(b, 3);
        u32 sc = arith(b, OpFSub, ff, sm, c3);
        u32 tm = arith(b, OpFMul, ff, cy, const_f32(b, 2));
        c3 = const_f32(b, 3);
        u32 tc = arith(b, OpFSub, ff, tm, c3);
        u32 face = op1(b, OpConvertFToU, t->t_u, {ext(b, ff, GLSL_NClamp, {ext(b, ff, GLSL_Floor, {cz}), zf, const_f32(b, 5)})});
        u32 axis = op1(b, OpShiftRightLogical, t->t_u, {face, const_u32(b, 1)});
        u32 neg = op1(b, OpINotEqual, t->t_b, {op1(b, OpBitwiseAnd, t->t_u, {face, const_u32(b, 1)}), const_u32(b, 0)});
        u32 cm1 = const_f32(b, -1);
        u32 cp1 = const_f32(b, 1);
        u32 sign = select(b, ff, neg, cm1, cp1);
        u32 nsc = op1(b, OpFNegate, ff, {sc});
        u32 ntc = op1(b, OpFNegate, ff, {tc});
        u32 is_x = op1(b, OpIEqual, t->t_b, {axis, const_u32(b, 0)});
        u32 is_y = op1(b, OpIEqual, t->t_b, {axis, const_u32(b, 1)});
        // x major: (sign, -tc, neg ? sc : -sc); y major: (sc, sign, neg ? -tc : tc); z major: (neg ? -sc : sc, -tc, sign)
        u32 x = select(b, ff, is_x, sign, select(b, ff, is_y, sc, select(b, ff, neg, nsc, sc)));
        u32 y = select(b, ff, is_x, ntc, select(b, ff, is_y, sign, ntc));
        u32 a1 = select(b, ff, neg, sc, nsc);
        u32 a2 = select(b, ff, is_y, select(b, ff, neg, ntc, tc), sign);
        u32 zz = select(b, ff, is_x, a1, a2);
        r = sample(t, f, TEX_CUBE, op1(b, OpCompositeConstruct, b->t_vec[3], {x, y, zz}));
        break;
    }
    case 0: {
        V3 sizes = fetch_sizes(t, fc, TEX_2D);
        if (f->op == Fetch_Get_Weights) {
            store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, weights(t, f, coords, sizes, 2));
            return;
        }
        if (t->mask_pixel_position != 0 && (t->p->guest_grid.sampler_mask & (1u << fc)) != 0) {
            // The retail MAD computes abs(VPOS) * scanline_map_xform.xy + scanline_map_xform.zw.
            // Keep the instruction's own UV on native targets and texture cameras.
            u32 ratio = extract(b, t->t_f, sys_vec4(t, Sys_Ndc_Scale), 3);
            u32 custom = op1(b, OpFOrdLessThan, t->t_b, {ratio, const_f32(b, 1)});
            Operand xo = {};
            xo.reg = t->p->guest_grid.xform;
            u32 xform = load_operand_raw(t, &xo);
            for (u32 k = 0; k < 2; k++) {
                u32 pos = extract(b, t->t_f, t->mask_pixel_position, k);
                u32 scaled = arith(b, OpFMul, t->t_f, pos, extract(b, t->t_f, xform, k));
                u32 uv = arith(b, OpFAdd, t->t_f, scaled, extract(b, t->t_f, xform, k + 2));
                coords.v[k] = select(b, t->t_f, custom, uv, coords.v[k]);
            }
        }
        V3 c = fetch_coords(t, f, coords, sizes, 2);
        r = sample(t, f, TEX_2D, op1(b, OpCompositeConstruct, b->t_vec[2], {c.v[0], c.v[1]}));
        break;
    }
    case 1: {
        // tfetch3D: a real 3D texture or stacked 2D layers, by the fetch constant's data dimension (dword 5 bits
        // 9-10: 2 = 3D) — both views are bound, the branch is dynamically uniform
        u32 d5 = ubo_dword(t, t->u_fetch, 0, fc * 6 + 5);
        u32 is3d = op1(b, OpIEqual, t->t_b, {op1(b, OpBitFieldUExtract, t->t_u, {d5, const_u32(b, 9), const_u32(b, 2)}), const_u32(b, 2)});
        u32 res = local_var(b, t->t_v4);
        u32 then_l = id(b);
        u32 else_l = id(b);
        u32 merge = id(b);
        op0(b, OpSelectionMerge, {merge, 0});
        branch_cond(b, is3d, then_l, else_l);
        label(b, then_l);
        {
            V3 s3 = fetch_sizes(t, fc, TEX_3D);
            if (f->op == Fetch_Get_Weights) {
                store(b, res, weights(t, f, coords, s3, 3));
            } else {
                V3 c = fetch_coords(t, f, coords, s3, 3);
                store(b, res, sample(t, f, TEX_3D, op1(b, OpCompositeConstruct, b->t_vec[3], {c.v[0], c.v[1], c.v[2]})));
            }
        }
        branch(b, merge);
        label(b, else_l);
        {
            V3 ss = fetch_sizes(t, fc, TEX_STACKED);
            if (f->op == Fetch_Get_Weights) {
                store(b, res, weights(t, f, coords, ss, 3));
            } else {
                store(b, res, sample_stacked(t, f, fetch_coords(t, f, coords, ss, 3), ss.v[2]));
            }
        }
        branch(b, merge);
        label(b, merge);
        r = load(b, t->t_v4, res);
        if (f->op == Fetch_Get_Weights) {
            store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, r);
            return;
        }
        break;
    }
    }
    // GPUSIGN_GAMMA: degammaed here, after the swizzle, as Xenia does (the host image holds the raw codes)
    r = fetch_gamma(t, fc, r);
    // the fetch constant's exp_adjust (dword 3 bits 13-18, signed) as the scale 2^exp_adjust (XeFetch.derived[n].y)
    r = arith(b, OpVectorTimesScalar, t->t_v4, r, bitcast(b, t->t_f, ubo_dword(t, t->u_fetch, 1, fc * 4 + 1)));
    store_fetch_result(t, f->dst_reg, f->dst_rel, f->dst_swz, r);
}

// ---- memory export ----

// one dword from up to four fixed-point components (Direct3D conversion rules)
static u32 pack_fixed(T *t, u32 v, const u32 widths[4], u32 numfmt) {
    Builder *b = &t->b;
    u32 ff = t->t_f;
    u32 out = const_u32(b, 0);
    u32 shift = 0;
    for (u32 k = 0; k < 4; k++) {
        u32 wd = widths[k];
        if (wd == 0) continue;
        u32 c = extract(b, ff, v, k);
        {
            u32 nan = op1(b, OpIsNan, t->t_b, {c});
            u32 z = const_f32(b, 0);
            c = select(b, ff, nan, z, c);
        }
        float umax = (float)((1ull << wd) - 1);
        float smax = (float)((1ull << (wd - 1)) - 1);
        // 0 unorm, 1 snorm, 2 uint, 3 sint
        u32 un;
        {
            u32 cl = ext(b, ff, GLSL_FClamp, {c, const_f32(b, 0), const_f32(b, 1)});
            u32 cm = const_f32(b, umax);
            u32 m = arith(b, OpFMul, ff, cl, cm);
            u32 h = const_f32(b, 0.5f);
            un = op1(b, OpConvertFToU, t->t_u, {arith(b, OpFAdd, ff, m, h)});
        }
        u32 sc;
        {
            u32 cl = ext(b, ff, GLSL_FClamp, {c, const_f32(b, -1), const_f32(b, 1)});
            u32 cm = const_f32(b, smax);
            sc = arith(b, OpFMul, ff, cl, cm);
            u32 ge = op1(b, OpFOrdGreaterThanEqual, t->t_b, {sc, const_f32(b, 0)});
            u32 hp = const_f32(b, 0.5f);
            u32 hn = const_f32(b, -0.5f);
            sc = arith(b, OpFAdd, ff, sc, select(b, ff, ge, hp, hn));
        }
        u32 sn = bitcast(b, t->t_u, op1(b, OpConvertFToS, t->t_i, {sc}));
        // integer: round half away from zero like the Direct3D conversion rules (Xenia), clamped to the field only to
        // keep the float -> int conversion defined
        u32 ui = op1(b, OpConvertFToU, t->t_u,
                     {ext(b, ff, GLSL_FClamp, {arith(b, OpFAdd, ff, c, const_f32(b, 0.5f)), const_f32(b, 0), const_f32(b, umax)})});
        u32 sr;
        {
            u32 ge = op1(b, OpFOrdGreaterThanEqual, t->t_b, {c, const_f32(b, 0)});
            u32 hp = const_f32(b, 0.5f);
            u32 hn = const_f32(b, -0.5f);
            sr = arith(b, OpFAdd, ff, c, select(b, ff, ge, hp, hn));
        }
        u32 si = bitcast(b, t->t_u, op1(b, OpConvertFToS, t->t_i, {ext(b, ff, GLSL_FClamp, {sr, const_f32(b, -smax - 1), const_f32(b, smax)})}));
        u32 q = select(b, t->t_u, op1(b, OpIEqual, t->t_b, {numfmt, const_u32(b, 1)}), sn, un);
        q = select(b, t->t_u, op1(b, OpIEqual, t->t_b, {numfmt, const_u32(b, 2)}), ui, q);
        q = select(b, t->t_u, op1(b, OpIEqual, t->t_b, {numfmt, const_u32(b, 3)}), si, q);
        u32 mask = (u32)((1ull << wd) - 1);
        q = op1(b, OpBitwiseAnd, t->t_u, {q, const_u32(b, mask)});
        out = op1(b, OpBitwiseOr, t->t_u, {out, op1(b, OpShiftLeftLogical, t->t_u, {q, const_u32(b, shift)})});
        shift += wd;
    }
    return out;
}

static u32 ex(Builder *b, u32 v, u32 i) { return extract(b, b->t_uint, v, i); }

static u32 fsel(T *t, u32 format, u32 f, u32 x, u32 y) {
    return select(&t->b, t->t_u, op1(&t->b, OpIEqual, t->t_b, {format, const_u32(&t->b, f)}), x, y);
}

// void xe_memexport_store(uvec4 eA, vec4 value, uint element): one formatted element of the stream eA describes,
// written through the XeSystem memexport table (guest base dwords -> device address, size)
static u32 memexport_store_fn(T *t) {
    if (t->fn_mstore != 0) return t->fn_mstore;
    Builder *b = &t->b;
    u32 uv4 = b->t_uvec[4];
    u32 tu = t->t_u, tb = t->t_b;
    Helper h = helper_begin(b, b->t_void, {uv4, t->t_v4, tu});
    u32 ea = h.params[0], v = h.params[1], k = h.params[2];
    u32 z = const_u32(b, 0);
    u32 base = op1(b, OpBitwiseAnd, tu, {ex(b, ea, 0), const_u32(b, 0x3fffffff)});
    u32 index = op1(b, OpBitwiseAnd, tu, {ex(b, ea, 1), const_u32(b, 0x7fffff)});
    u32 fw = ex(b, ea, 2);
    u32 count = op1(b, OpBitwiseAnd, tu, {ex(b, ea, 3), const_u32(b, 0x7fffff)});
    // the stream constant's fixed bits: all((eA >> (30, 23, 20, 23)) == (1, 0x96, 0x4b0, 0x96))
    u32 shifted = op1(b, OpShiftRightLogical, uv4,
                      {ea, const_composite(b, uv4, {const_u32(b, 30), const_u32(b, 23), const_u32(b, 20), const_u32(b, 23)})});
    u32 valid = op1(b, OpAll, tb,
                    {op1(b, OpIEqual, b->t_bvec[4],
                         {shifted, const_composite(b, uv4, {const_u32(b, 1), const_u32(b, 0x96), const_u32(b, 0x4b0), const_u32(b, 0x96)})})});
    // the table entry whose range holds the stream's base (one entry per exported buffer: a game exporting several
    // arrays of one buffer, as the particle systems' records, has a stream constant per array inside it)
    u32 found = const_bool(b, false);
    u32 size = z, skip = z, alo = z, ahi = z;
    u32 entry = z; // ABI 7: the matched entry, set 2's exports[entry]
    for (u32 e_ = 0; e_ < 4; e_++) {
        if (t->abi6) t->meta.module_meta.system_rows |= 1u << (sys_row(Sys_Memexport) + e_);
        u32 pt = type_ptr(b, SC_Uniform, uv4);
        u32 e = load(b, uv4, access(b, pt, t->u_sys, {const_u32(b, (u32)Sys_Memexport), const_u32(b, e_)}));
        u32 d = op1(b, OpISub, tu, {base, ex(b, e, 0)});
        u32 m = op1(b, OpLogicalAnd, tb, {op1(b, OpULessThan, tb, {d, ex(b, e, 1)}), op1(b, OpLogicalNot, tb, {found})});
        size = select(b, tu, m, ex(b, e, 1), size);
        skip = select(b, tu, m, d, skip);
        alo = select(b, tu, m, ex(b, e, 2), alo);
        ahi = select(b, tu, m, ex(b, e, 3), ahi);
        if (t->views) entry = select(b, tu, m, const_u32(b, e_), entry);
        found = op1(b, OpLogicalOr, tb, {found, m});
    }
    u32 format = op1(b, OpBitFieldUExtract, tu, {fw, const_u32(b, 8), const_u32(b, 6)});
    // SurfaceNumberFormat: bit 16 signed, bit 17 integer (0 unorm, 1 snorm, 2 uint, 3 sint; float formats ignore it)
    u32 numfmt = op1(b, OpBitFieldUExtract, tu, {fw, const_u32(b, 16), const_u32(b, 2)});
    u32 swap_rb = op1(b, OpINotEqual, tb, {op1(b, OpBitwiseAnd, tu, {fw, const_u32(b, 1u << 19)}), z});
    u32 endian = op1(b, OpBitwiseAnd, tu, {fw, const_u32(b, 7)});
    u32 is4 = op1(b, OpIEqual, tb, {format, const_u32(b, 38)});
    u32 is2 = op1(b, OpLogicalOr, tb,
                  {op1(b, OpLogicalOr, tb, {op1(b, OpIEqual, tb, {format, const_u32(b, 37)}), op1(b, OpIEqual, tb, {format, const_u32(b, 32)})}),
                   op1(b, OpIEqual, tb, {format, const_u32(b, 26)})});
    u32 elem;
    {
        u32 c4 = const_u32(b, 4);
        u32 c2 = const_u32(b, 2);
        u32 c1 = const_u32(b, 1);
        u32 inner = select(b, tu, is2, c2, c1);
        elem = select(b, tu, is4, c4, inner);
    }
    u32 ik = op1(b, OpIAdd, tu, {index, k});
    u32 off = op1(b, OpIAdd, tu, {skip, op1(b, OpIMul, tu, {ik, elem})}); // dwords from the entry's base
    u32 in_count = op1(b, OpULessThan, tb, {ik, count});
    u32 in_size = op1(b, OpULessThanEqual, tb, {op1(b, OpIAdd, tu, {off, elem}), size});
    u32 go = op1(b, OpLogicalAnd, tb, {op1(b, OpLogicalAnd, tb, {valid, found}), op1(b, OpLogicalAnd, tb, {in_count, in_size})});
    // formats this export packs; any other writes nothing (Xenia writes nothing for formats it cannot pack)
    u32 known = const_bool(b, false);
    static const u32 kfs[9] = {6, 7, 25, 26, 31, 32, 36, 37, 38};
    for (u32 kf : kfs) known = op1(b, OpLogicalOr, tb, {known, op1(b, OpIEqual, tb, {format, const_u32(b, kf)})});
    go = op1(b, OpLogicalAnd, tb, {go, known});
    If g = if_begin(b, go);
    u32 vs = op1(b, OpVectorShuffle, t->t_v4, {v, v, 2, 1, 0, 3});
    u32 vv = select(b, t->t_v4, op1(b, OpCompositeConstruct, b->t_bvec[4], {swap_rb, swap_rb, swap_rb, swap_rb}), vs, v);
    u32 bits = bitcast(b, uv4, vv);
    u32 h01 = ext(b, tu, GLSL_PackHalf2x16, {op1(b, OpVectorShuffle, b->t_vec[2], {vv, vv, 0, 1})});
    u32 h23 = ext(b, tu, GLSL_PackHalf2x16, {op1(b, OpVectorShuffle, b->t_vec[2], {vv, vv, 2, 3})});
    static const u32 w8888[4] = {8, 8, 8, 8}, w2101010[4] = {10, 10, 10, 2}, w1616[4] = {16, 16, 0, 0};
    u32 p8888 = pack_fixed(t, vv, w8888, numfmt);
    u32 p2101010 = pack_fixed(t, vv, w2101010, numfmt);
    u32 p1616 = pack_fixed(t, vv, w1616, numfmt);
    u32 p1616b = pack_fixed(t, op1(b, OpVectorShuffle, t->t_v4, {vv, vv, 2, 3, 0, 1}), w1616, numfmt);
    u32 w0 = ex(b, bits, 0);
    w0 = fsel(t, format, 6, p8888, w0);
    w0 = fsel(t, format, 7, p2101010, w0);
    w0 = fsel(t, format, 25, p1616, w0);
    w0 = fsel(t, format, 26, p1616, w0);
    w0 = fsel(t, format, 31, h01, w0);
    w0 = fsel(t, format, 32, h01, w0);
    u32 w1 = fsel(t, format, 26, p1616b, ex(b, bits, 1));
    w1 = fsel(t, format, 32, h23, w1);
    u32 words = op1(b, OpCompositeConstruct, uv4, {w0, w1, ex(b, bits, 2), ex(b, bits, 3)});
    // Endian128: 0-3 per dword, 4 8in64 (dword pairs swapped), 5 8in128 (dwords reversed)
    u32 e32;
    {
        u32 ge4 = op1(b, OpUGreaterThanEqual, tb, {endian, const_u32(b, 4)});
        u32 c2 = const_u32(b, 2);
        e32 = select(b, tu, ge4, c2, endian);
    }
    words = endian_swap(t, 4, words, e32);
    u32 pair = op1(b, OpVectorShuffle, uv4, {words, words, 1, 0, 3, 2});
    u32 rev = op1(b, OpVectorShuffle, uv4, {words, words, 3, 2, 1, 0});
    u32 is64 = op1(b, OpIEqual, tb, {endian, const_u32(b, 4)});
    u32 is128 = op1(b, OpIEqual, tb, {endian, const_u32(b, 5)});
    words = select(b, uv4, op1(b, OpCompositeConstruct, b->t_bvec[4], {is64, is64, is64, is64}), pair, words);
    words = select(b, uv4, op1(b, OpCompositeConstruct, b->t_bvec[4], {is128, is128, is128, is128}), rev, words);
    if (t->views) {
        // ABI 7: alo is the byte offset of the entry's range in exports[entry] (a multiple of 4)
        u32 first = op1(b, OpIAdd, tu, {op1(b, OpShiftRightLogical, tu, {alo, const_u32(b, 2)}), off});
        for (u32 j = 0; j < 4; j++) {
            u32 word = access(b, t->t_sb_word, t->v_exports, {entry, const_u32(b, 0), op1(b, OpIAdd, tu, {first, const_u32(b, j)})});
            if (j > 0) {
                If jf = if_begin(b, op1(b, OpULessThan, tb, {const_u32(b, j), elem}));
                store(b, word, ex(b, words, j));
                if_end(b, jf);
            } else {
                store(b, word, ex(b, words, 0));
            }
        }
    } else {
        u32 ptr = bitcast(b, t->t_words_ptr, op1(b, OpCompositeConstruct, b->t_uvec[2], {alo, ahi}));
        for (u32 j = 0; j < 4; j++) {
            if (j > 0) {
                If jf = if_begin(b, op1(b, OpULessThan, tb, {const_u32(b, j), elem}));
                op0(b, OpStore,
                    {access(b, t->t_word_ptr, ptr, {const_u32(b, 0), op1(b, OpIAdd, tu, {off, const_u32(b, j)})}), ex(b, words, j), 2, 4});
                if_end(b, jf);
            } else {
                op0(b, OpStore, {access(b, t->t_word_ptr, ptr, {const_u32(b, 0), off}), ex(b, words, 0), 2, 4});
            }
        }
    }
    if_end(b, g);
    op0(b, OpReturn);
    b->block_open = false;
    helper_end(b, &h);
    t->fn_mstore = h.id;
    return h.id;
}

// at `alloc export` and at the end: store every eM# written since the previous flush (Xenia ExportToMemory)
void memexport_flush(T *t) {
    Builder *b = &t->b;
    u32 z = const_u32(b, 0);
    u32 mask = load(b, t->t_u, t->v_em_mask);
    If outer = if_begin(b, op1(b, OpINotEqual, t->t_b, {mask, z}));
    u32 ea = bitcast(b, b->t_uvec[4], load(b, t->t_v4, t->v_ea));
    u32 fn = memexport_store_fn(t);
    for (u32 k = 0; k < 5; k++) {
        if ((t->p->exports & (1ull << (EXPORT_DATA0 + k))) == 0) continue; // eM# the program never writes
        If g = if_begin(b, op1(b, OpINotEqual, t->t_b, {op1(b, OpBitwiseAnd, t->t_u, {mask, const_u32(b, 1u << k)}), z}));
        u32 v = load(b, t->t_v4, access(b, t->t_pf_v4, t->v_em, {const_u32(b, k)}));
        call(b, b->t_void, fn, {ea, v, const_u32(b, k)});
        if_end(b, g);
    }
    store(b, t->v_em_mask, z);
    if_end(b, outer);
}

// HALO3_RES_SCALE: where in its guest pixel a host pixel's VPOS (the PsParamGen position) is taken. On the Xbox VPOS
// is the pixel's integer position, its top-left corner; at N x N host pixels per guest pixel (pixel_scale 1 / N) it
// gets a fraction, and Halo 3's pixel shaders use it two ways that need different ones:
// - as a texel or pixel index: unnormalized fetches of the screen buffers at VPOS itself (the material lighting
//   passes read the albedo and normal buffers so; Xenos point sampling takes the texel whose corner that is) and
//   floor(VPOS / block) patterns (stencil_stipple). The host pixel's top-left corner, floor(FragCoord) / N (as
//   Xenia), reads the host pixel's own texel and keeps the guest pixel boundaries.
// - as a sample position: normalized fetches at (VPOS + 0.5) / size (shadow_apply's depth and normal buffers,
//   static_per_vertex_color's albedo, active camo, displacement) and positions reconstructed from it. With the
//   corner, VPOS + 0.5 is (N - 1) / 2 host pixels right of and below the host pixel's centre, so at 3x those passes
//   shaded each pixel with its lower-right neighbour's depth, normal or albedo (a one-pixel fringe along silhouettes,
//   the real-time shadows' edges). The host pixel's centre less half a guest pixel, (floor(FragCoord) + 0.5) / N -
//   0.5, puts VPOS + 0.5 on the host pixel's centre, and VPOS where the Xbox has it relative to that centre.
// A shader gets the centre when one of its normalized texture fetches takes coordinates derived from VPOS and none
// is unnormalized (straight-line per-component data flow from the param gen register; a fetch's result is data, not
// position). Every other shader keeps the corner. At N = 1 both are the integer position.
static bool derived_from(const u8 derived[64], const Operand *o) {
    if (!o->is_temp || o->rel != 0 || o->reg >= 64) return false;
    for (int k = 0; k < 4; k++)
        if (derived[o->reg] & (1u << o->swizzle[k])) return true;
    return false;
}

bool param_gen_centred(Program *p, u32 pg) {
    if (pg >= 64 || (p->unfed_reads & (1ull << pg)) == 0) return false;
    u8 derived[64] = {}; // per register, a bit per component derived from VPOS (x, y)
    derived[pg] = 0x3;
    bool sample = false;
    for (const Instr &in : p->instrs) {
        switch (in.kind) {
        case Instr_Alu: {
            const Alu *a = &in.alu;
            if (a->is_export) continue;
            bool v = false, s = false;
            for (int k = 0; k < (int)vec_op_operands[a->vec_op]; k++) v = v || derived_from(derived, &a->vec_src[k]);
            for (int k = 0; k < a->sca_src_count; k++) s = s || derived_from(derived, &a->sca_src[k]);
            if (a->vec_mask != 0 && a->vec_dest < 64) {
                if (v) derived[a->vec_dest] |= (u8)a->vec_mask;
                else derived[a->vec_dest] &= (u8)~(u8)a->vec_mask;
            }
            if (a->sca_mask != 0 && a->sca_dest < 64) {
                if (s) derived[a->sca_dest] |= (u8)a->sca_mask;
                else derived[a->sca_dest] &= (u8)~(u8)a->sca_mask;
            }
            break;
        }
        case Instr_Tfetch: {
            const Texture_Fetch *f = &in.tf;
            if (f->op == Fetch_Texture_Fetch || f->op == Fetch_Get_Weights) {
                if (f->unnormalized) return false;
                if (f->src_reg < 64)
                    for (u32 k = 0; k < 2; k++)
                        if (derived[f->src_reg] & (1u << ((f->src_swz >> (2 * k)) & 3))) sample = true;
            }
            if (f->dst_reg < 64 && !f->dst_rel)
                for (u32 k = 0; k < 4; k++)
                    if (fetch_dst_component(f->dst_swz, k) != 7) derived[f->dst_reg] &= (u8)~(u8)(1u << k);
            break;
        }
        case Instr_Vfetch:
            break;
        }
    }
    return sample;
}

} // namespace xenos
