// Fixed host modules the device pairs with translated shaders.
//
// Tessellated draws (DrawIndexedTessellatedVertices: Halo 3's water, D3DTPT_TRIPATCH in D3DTM_ADAPTIVE): host
// pipeline = tess_vs -> tess_tcs -> the translated Tessellation_Eval module (the guest vertex shader, which fetches
// everything itself by patch index, Xenia's kTriangleDomainPatchIndexed) -> the translated pixel shader. As Xenia's
// tessellation_adaptive.vs + adaptive_triangle.hs (3-Clause BSD):
//   - the draw's "index buffer" is the factor buffer (three float32 edge factors per patch, in the guest byte order
//     XeSystem.tessellation.z names), bound as 32-bit indices with patchControlPoints 3: gl_VertexIndex is a factor's
//     bits, and tess_vs passes factor + 1, clamped to XeSystem.tessellation.xy (VGT_HOS_MIN / MAX_TESS_LEVEL + 1);
//   - tess_tcs (OutputVertices 1): guest edge 0 is v0 -> v1, 1 is v1 -> v2, 2 is v2 -> v0; Vulkan's TessLevelOuter 0
//     is the U0 edge (v1 -> v2), 1 the V0 edge (v2 -> v0), 2 the W0 edge (v0 -> v1); the inner level is the least of
//     the edges. The TES numbers its patch by gl_PrimitiveID + XeSystem.vertex.x.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "spirv.h"

namespace xenos {

static const Decoration Dec_Patch = (Decoration)15;

static u32 helper_system_block(Builder *b) {
    u32 uv4 = b->t_uvec[4];
    u32 v4 = b->t_vec[4];
    u32 mem4 = type_array(b, uv4, 4, 16);
    u32 planes = type_array(b, v4, SYS_CLIP_PLANES, 16);
    u32 st = type_struct(b, {v4, v4, v4, uv4, v4, mem4, v4, uv4, v4, planes});
    decorate(b, st, Dec_Block);
    for (u32 i = 0; i < 10; i++) member_decorate(b, st, i, Dec_Offset, {SYS_MEMBER_OFFSETS[i]});
    name(b, st, S("XeSystem"));
    u32 sys = global_var(b, SC_Uniform, st);
    decorate(b, sys, Dec_DescriptorSet, {SET_CONSTANTS});
    decorate(b, sys, Dec_Binding, {BINDING_SYSTEM});
    return sys;
}

static void entry_point(Builder *b, u32 model, u32 fn, Ids interface) {
    Array<u32> head = {};
    head.push(model);
    head.push(fn);
    Array<u32> ep = str_words(S("main"));
    head.append(ep);
    head.append(interface.p, interface.n);
    emitv(&b->entry_points, OpEntryPoint, Ids(), head);
    ep.free_all();
    head.free_all();
}

static u32 shl(Builder *b, u32 x, u32 n) { return op1(b, OpShiftLeftLogical, b->t_uint, {x, const_u32(b, n)}); }
static u32 shr(Builder *b, u32 x, u32 n) { return op1(b, OpShiftRightLogical, b->t_uint, {x, const_u32(b, n)}); }
static u32 band(Builder *b, u32 x, u32 m) { return op1(b, OpBitwiseAnd, b->t_uint, {x, const_u32(b, m)}); }
static u32 bor(Builder *b, u32 x, u32 y) { return op1(b, OpBitwiseOr, b->t_uint, {x, y}); }
static u32 is_u(Builder *b, u32 e, u32 v) { return op1(b, OpIEqual, b->t_bool, {e, const_u32(b, v)}); }

// version: the pack's SPIR-V version (SPIRV_VERSION_1_5 for ABI 7), as the translated modules it is linked with
Array<u32> helper_tess_vs(Module_Meta *meta, u32 version) {
    Builder bb = {};
    Builder *b = &bb;
    builder_init(b);
    b->version = version;
    capability(b, 1);
    emit(&b->memory_model, OpMemoryModel, {0, 1});
    u32 sys = helper_system_block(b);
    u32 vi = global_var(b, SC_Input, b->t_int);
    decorate(b, vi, Dec_BuiltIn, {(u32)BI_VertexIndex});
    u32 out = global_var(b, SC_Output, b->t_float);
    decorate(b, out, Dec_Location, {0});
    name(b, out, S("out_edge_factor"));
    u32 fn = id(b);
    u32 ft = type_get(b, OpTypeFunction, {b->t_void});
    op0(b, OpFunction, {b->t_void, fn, 0, ft});
    label(b, id(b));
    if (meta) meta->system_rows |= 1u << sys_row(Sys_Tessellation);
    u32 pt = type_ptr(b, SC_Uniform, b->t_vec[4]);
    u32 tess = load(b, b->t_vec[4], access(b, pt, sys, {const_u32(b, (u32)Sys_Tessellation)}));
    u32 endian = bitcast(b, b->t_uint, extract(b, b->t_float, tess, 2));
    u32 w = bitcast(b, b->t_uint, load(b, b->t_int, vi));
    u32 u = b->t_uint;
    u32 x = shl(b, band(b, w, 0x00ff00ff), 8);
    u32 y = band(b, shr(b, w, 8), 0x00ff00ff);
    u32 s8in16 = bor(b, x, y);
    x = shl(b, w, 16);
    y = shr(b, w, 16);
    u32 s16in32 = bor(b, x, y);
    x = shl(b, s8in16, 16);
    y = shr(b, s8in16, 16);
    u32 s8in32 = bor(b, x, y);
    u32 r = select(b, u, is_u(b, endian, 1), s8in16, w);
    r = select(b, u, is_u(b, endian, 2), s8in32, r);
    r = select(b, u, is_u(b, endian, 3), s16in32, r);
    u32 rf = bitcast(b, b->t_float, r);
    u32 one = const_f32(b, 1);
    u32 factor = arith(b, OpFAdd, b->t_float, rf, one);
    factor = ext(b, b->t_float, GLSL_NClamp, {factor, extract(b, b->t_float, tess, 0), extract(b, b->t_float, tess, 1)});
    store(b, out, factor);
    op0(b, OpReturn);
    op0(b, OpFunctionEnd);
    entry_point(b, 0, fn, {vi, out, sys}); // Vertex
    Array<u32> words = builder_finish(b);
    builder_destroy(b);
    return words;
}

Array<u32> helper_tess_tcs(u32 version) {
    Builder bb = {};
    Builder *b = &bb;
    builder_init(b);
    b->version = version;
    capability(b, 1);
    capability(b, 3); // Tessellation
    emit(&b->memory_model, OpMemoryModel, {0, 1});
    u32 f = b->t_float;
    u32 in_t = type_array(b, f, 32); // gl_MaxPatchVertices
    u32 factors = global_var(b, SC_Input, in_t);
    decorate(b, factors, Dec_Location, {0});
    name(b, factors, S("in_edge_factor"));
    u32 outer = global_var(b, SC_Output, type_array(b, f, 4));
    u32 inner = global_var(b, SC_Output, type_array(b, f, 2));
    decorate(b, outer, Dec_BuiltIn, {11}); // TessLevelOuter
    decorate(b, outer, Dec_Patch);
    decorate(b, inner, Dec_BuiltIn, {12}); // TessLevelInner
    decorate(b, inner, Dec_Patch);
    u32 fn = id(b);
    u32 ft = type_get(b, OpTypeFunction, {b->t_void});
    op0(b, OpFunction, {b->t_void, fn, 0, ft});
    label(b, id(b));
    u32 pin = type_ptr(b, SC_Input, f);
    u32 pout = type_ptr(b, SC_Output, f);
    u32 e[3];
    for (u32 k = 0; k < 3; k++) e[k] = load(b, f, access(b, pin, factors, {const_u32(b, k)}));
    store(b, access(b, pout, outer, {const_u32(b, 0)}), e[1]); // U0: v1 -> v2
    store(b, access(b, pout, outer, {const_u32(b, 1)}), e[2]); // V0: v2 -> v0
    store(b, access(b, pout, outer, {const_u32(b, 2)}), e[0]); // W0: v0 -> v1
    store(b, access(b, pout, outer, {const_u32(b, 3)}), e[0]); // (quads only)
    u32 m = ext(b, f, GLSL_FMin, {ext(b, f, GLSL_FMin, {e[0], e[1]}), e[2]});
    store(b, access(b, pout, inner, {const_u32(b, 0)}), m);
    store(b, access(b, pout, inner, {const_u32(b, 1)}), m); // (quads only)
    op0(b, OpReturn);
    op0(b, OpFunctionEnd);
    entry_point(b, 1, fn, {factors, outer, inner}); // TessellationControl
    emit(&b->exec_modes, OpExecutionMode, {fn, 26, 1}); // OutputVertices 1
    Array<u32> words = builder_finish(b);
    builder_destroy(b);
    return words;
}

static u32 gt(Builder *b, u32 x, u32 y) { return op1(b, OpFOrdGreaterThan, b->t_bool, {x, y}); }

// squared edge lengths of the three positions in pos (an Input array): [0] 12, [1] 20, [2] 01; then the strip order
// vi (the longest edge picks it: 12: 0123, 20: 1203, 01: 2013)
static void rect_order(Builder *b, u32 piv4, u32 pos, u32 vi[3]) {
    u32 f = b->t_float, i = b->t_int, v4 = b->t_vec[4];
    u32 edge[3];
    for (int k = 0; k < 3; k++) {
        u32 p0 = load(b, v4, access(b, piv4, pos, {const_i32(b, (i32)((1 + k) % 3))}));
        u32 p1 = load(b, v4, access(b, piv4, pos, {const_i32(b, (i32)((2 + k) % 3))}));
        u32 x1 = extract(b, f, p1, 0);
        u32 x0 = extract(b, f, p0, 0);
        u32 dx = arith(b, OpFSub, f, x1, x0);
        u32 y1 = extract(b, f, p1, 1);
        u32 y0 = extract(b, f, p0, 1);
        u32 dy = arith(b, OpFSub, f, y1, y0);
        u32 xx = arith(b, OpFMul, f, dx, dx);
        u32 yy = arith(b, OpFMul, f, dy, dy);
        edge[k] = arith(b, OpFAdd, f, xx, yy);
    }
    u32 cond = op1(b, OpLogicalAnd, b->t_bool, {gt(b, edge[0], edge[1]), gt(b, edge[0], edge[2])});
    u32 c0 = const_i32(b, 0);
    u32 g12 = gt(b, edge[1], edge[2]);
    u32 c1 = const_i32(b, 1);
    u32 c2 = const_i32(b, 2);
    u32 inner = select(b, i, g12, c1, c2);
    u32 first = select(b, i, cond, c0, inner);
    vi[0] = first;
    for (int k = 1; k < 3; k++) {
        u32 n = op1(b, OpIAdd, i, {first, const_i32(b, k)});
        u32 lt = op1(b, OpSLessThan, b->t_bool, {n, const_i32(b, 3)});
        u32 wrapped = op1(b, OpISub, i, {n, const_i32(b, 3)});
        vi[k] = select(b, i, lt, n, wrapped);
    }
}

// c - a + d (v1 - v0 + v2); arith marks it NoContraction, as Xenia
static u32 mirror(Builder *b, u32 ty, u32 a, u32 c, u32 d) { return arith(b, OpFAdd, ty, arith(b, OpFSub, ty, c, a), d); }

// Rectangle lists (D3DPT_RECTLIST): the Xenos makes each three vertices a screen-aligned rectangle, the fourth corner
// mirrored across the longest edge (the diagonal). A host geometry shader does it, as Xenia's built-in rectangle-list
// geometry shader (spirv_builtin_geometry_shader.cc, 3-Clause BSD): the longest edge picks the strip order (12: 0123,
// 20: 1203, 01: 2013) and the fourth vertex is v1 - v0 + v2 for the position, the clip distances and every
// interpolator. One module per set of vertex shader outputs (`locations`, the translated VS's interface mask).
Array<u32> helper_rect_gs(u32 locations, u32 version) {
    Builder bb = {};
    Builder *b = &bb;
    builder_init(b);
    b->version = version;
    capability(b, 1);
    capability(b, 2);  // Geometry
    capability(b, 32); // ClipDistance
    emit(&b->memory_model, OpMemoryModel, {0, 1});
    u32 v4 = b->t_vec[4];
    u32 f = b->t_float;
    Array<u32> interface = {};
    u32 in_pos = global_var(b, SC_Input, type_array(b, v4, 3));
    decorate(b, in_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 cd_t = type_array(b, f, SYS_CLIP_PLANES);
    u32 in_cd = global_var(b, SC_Input, type_array(b, cd_t, 3));
    decorate(b, in_cd, Dec_BuiltIn, {3}); // ClipDistance
    u32 out_pos = global_var(b, SC_Output, v4);
    decorate(b, out_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 out_cd = global_var(b, SC_Output, cd_t);
    decorate(b, out_cd, Dec_BuiltIn, {3});
    for (u32 v : {in_pos, in_cd, out_pos, out_cd}) interface.push(v);
    u32 ins[32] = {}, outs[32] = {};
    for (u32 l = 0; l < 32; l++) {
        if ((locations & (1u << l)) == 0) continue;
        ins[l] = global_var(b, SC_Input, type_array(b, v4, 3));
        decorate(b, ins[l], Dec_Location, {l});
        outs[l] = global_var(b, SC_Output, v4);
        decorate(b, outs[l], Dec_Location, {l});
        interface.push(ins[l]);
        interface.push(outs[l]);
    }
    u32 fn = id(b);
    u32 ft = type_get(b, OpTypeFunction, {b->t_void});
    op0(b, OpFunction, {b->t_void, fn, 0, ft});
    label(b, id(b));
    u32 piv4 = type_ptr(b, SC_Input, v4);
    u32 picd = type_ptr(b, SC_Input, cd_t);
    u32 vi[3];
    rect_order(b, piv4, in_pos, vi);
    for (int k = 0; k < 3; k++) {
        for (u32 l = 0; l < 32; l++) {
            if (ins[l] == 0) continue;
            store(b, outs[l], load(b, v4, access(b, piv4, ins[l], {vi[k]})));
        }
        store(b, out_pos, load(b, v4, access(b, piv4, in_pos, {vi[k]})));
        store(b, out_cd, load(b, cd_t, access(b, picd, in_cd, {vi[k]})));
        op0(b, OpEmitVertex);
    }
    for (u32 l = 0; l < 32; l++) {
        if (ins[l] == 0) continue;
        u32 a = load(b, v4, access(b, piv4, ins[l], {vi[0]}));
        u32 c = load(b, v4, access(b, piv4, ins[l], {vi[1]}));
        u32 d = load(b, v4, access(b, piv4, ins[l], {vi[2]}));
        store(b, outs[l], mirror(b, v4, a, c, d));
    }
    {
        u32 a = load(b, v4, access(b, piv4, in_pos, {vi[0]}));
        u32 c = load(b, v4, access(b, piv4, in_pos, {vi[1]}));
        u32 d = load(b, v4, access(b, piv4, in_pos, {vi[2]}));
        store(b, out_pos, mirror(b, v4, a, c, d));
        u32 pf = type_ptr(b, SC_Input, f);
        u32 po = type_ptr(b, SC_Output, f);
        for (u32 k = 0; k < SYS_CLIP_PLANES; k++) {
            u32 ca = load(b, f, access(b, pf, in_cd, {vi[0], const_u32(b, k)}));
            u32 cc = load(b, f, access(b, pf, in_cd, {vi[1], const_u32(b, k)}));
            u32 cdd = load(b, f, access(b, pf, in_cd, {vi[2], const_u32(b, k)}));
            u32 dst = access(b, po, out_cd, {const_u32(b, k)});
            store(b, dst, mirror(b, f, ca, cc, cdd));
        }
    }
    op0(b, OpEmitVertex);
    op0(b, OpEndPrimitive);
    op0(b, OpReturn);
    op0(b, OpFunctionEnd);
    entry_point(b, 3, fn, interface); // Geometry
    emit(&b->exec_modes, OpExecutionMode, {fn, 22});    // Triangles
    emit(&b->exec_modes, OpExecutionMode, {fn, 0, 1});  // Invocations 1
    emit(&b->exec_modes, OpExecutionMode, {fn, 29});    // OutputTriangleStrip
    emit(&b->exec_modes, OpExecutionMode, {fn, 26, 4}); // OutputVertices 4
    interface.free_all();
    Array<u32> words = builder_finish(b);
    builder_destroy(b);
    return words;
}

// A + u (B - A) + v (C - A) for a vec4
static u32 corner4(Builder *b, u32 t, u32 a, u32 c, u32 d, u32 u, u32 v) {
    u32 ab = op1(b, OpVectorTimesScalar, t, {arith(b, OpFSub, t, c, a), u});
    u32 ac = op1(b, OpVectorTimesScalar, t, {arith(b, OpFSub, t, d, a), v});
    return arith(b, OpFAdd, t, a, arith(b, OpFAdd, t, ab, ac));
}

// Rectangle lists without a geometry stage (MoltenVK has none): the same four corners from a tessellator. The draw is
// a patch list of three control points (the guest's three vertices run through the translated vertex shader as they
// do for helper_rect_gs); the tessellation control stage passes them on with every level 1; the evaluation stage
// (quad domain: one quad, its corners (u, v) = (0,0) (1,0) (0,1) (1,1)) places each corner as A + u (B - A) + v (C - A),
// where A is the right-angle vertex, the one the longest edge does not touch (helper_rect_gs's vi[0]), and B, C the
// others, so (1,1) is B - A + C, the mirrored fourth vertex. Position, clip distances and every interpolator are
// affine in the corner, as in the geometry shader. One module for both stages (two entry points, both "main"), per set
// of vertex shader outputs.
Array<u32> helper_rect_tess(u32 locations, u32 version) {
    Builder bb = {};
    Builder *b = &bb;
    builder_init(b);
    b->version = version;
    capability(b, 1);
    capability(b, 3);  // Tessellation
    capability(b, 32); // ClipDistance
    emit(&b->memory_model, OpMemoryModel, {0, 1});
    u32 v4 = b->t_vec[4];
    u32 f = b->t_float;
    u32 i = b->t_int;
    u32 cd_t = type_array(b, f, SYS_CLIP_PLANES);
    // stage inputs (the vertex shader's outputs, per control point): the control stage reads them, the evaluation stage
    // reads what the control stage writes (a separate output set, three control points)
    u32 in_pos = global_var(b, SC_Input, type_array(b, v4, 32));
    decorate(b, in_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 in_cd = global_var(b, SC_Input, type_array(b, cd_t, 32));
    decorate(b, in_cd, Dec_BuiltIn, {3});
    u32 tcs_pos = global_var(b, SC_Output, type_array(b, v4, 3));
    decorate(b, tcs_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 tcs_cd = global_var(b, SC_Output, type_array(b, cd_t, 3));
    decorate(b, tcs_cd, Dec_BuiltIn, {3});
    u32 invocation = global_var(b, SC_Input, i);
    decorate(b, invocation, Dec_BuiltIn, {8}); // InvocationId
    u32 outer = global_var(b, SC_Output, type_array(b, f, 4));
    u32 inner = global_var(b, SC_Output, type_array(b, f, 2));
    decorate(b, outer, Dec_BuiltIn, {11}); // TessLevelOuter
    decorate(b, outer, Dec_Patch);
    decorate(b, inner, Dec_BuiltIn, {12}); // TessLevelInner
    decorate(b, inner, Dec_Patch);
    Array<u32> tcs_interface = {};
    for (u32 v : {in_pos, in_cd, tcs_pos, tcs_cd, invocation, outer, inner}) tcs_interface.push(v);
    // evaluation stage: its own inputs (the control stage's outputs) and outputs
    u32 te_pos = global_var(b, SC_Input, type_array(b, v4, 32));
    decorate(b, te_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 te_cd = global_var(b, SC_Input, type_array(b, cd_t, 32));
    decorate(b, te_cd, Dec_BuiltIn, {3});
    u32 coord = global_var(b, SC_Input, b->t_vec[3]);
    decorate(b, coord, Dec_BuiltIn, {13}); // TessCoord
    u32 out_pos = global_var(b, SC_Output, v4);
    decorate(b, out_pos, Dec_BuiltIn, {(u32)BI_Position});
    u32 out_cd = global_var(b, SC_Output, cd_t);
    decorate(b, out_cd, Dec_BuiltIn, {3});
    Array<u32> tes_interface = {};
    for (u32 v : {te_pos, te_cd, coord, out_pos, out_cd}) tes_interface.push(v);
    u32 tcs_in[32] = {}, tcs_out[32] = {}, tes_in[32] = {}, tes_out[32] = {};
    for (u32 l = 0; l < 32; l++) {
        if ((locations & (1u << l)) == 0) continue;
        tcs_in[l] = global_var(b, SC_Input, type_array(b, v4, 32));
        decorate(b, tcs_in[l], Dec_Location, {l});
        tcs_out[l] = global_var(b, SC_Output, type_array(b, v4, 3));
        decorate(b, tcs_out[l], Dec_Location, {l});
        tes_in[l] = global_var(b, SC_Input, type_array(b, v4, 32));
        decorate(b, tes_in[l], Dec_Location, {l});
        tes_out[l] = global_var(b, SC_Output, v4);
        decorate(b, tes_out[l], Dec_Location, {l});
        tcs_interface.push(tcs_in[l]);
        tcs_interface.push(tcs_out[l]);
        tes_interface.push(tes_in[l]);
        tes_interface.push(tes_out[l]);
    }
    u32 ft = type_get(b, OpTypeFunction, {b->t_void});

    // ---- tessellation control: pass the control point through, every level 1 ----
    u32 tcs = id(b);
    op0(b, OpFunction, {b->t_void, tcs, 0, ft});
    label(b, id(b));
    u32 piv4 = type_ptr(b, SC_Input, v4);
    u32 pov4 = type_ptr(b, SC_Output, v4);
    u32 picd = type_ptr(b, SC_Input, cd_t);
    u32 pocd = type_ptr(b, SC_Output, cd_t);
    u32 inv = load(b, i, invocation);
    {
        u32 dst = access(b, pov4, tcs_pos, {inv});
        store(b, dst, load(b, v4, access(b, piv4, in_pos, {inv})));
        dst = access(b, pocd, tcs_cd, {inv});
        store(b, dst, load(b, cd_t, access(b, picd, in_cd, {inv})));
    }
    for (u32 l = 0; l < 32; l++) {
        if (tcs_in[l] == 0) continue;
        u32 dst = access(b, pov4, tcs_out[l], {inv});
        store(b, dst, load(b, v4, access(b, piv4, tcs_in[l], {inv})));
    }
    u32 pof = type_ptr(b, SC_Output, f);
    u32 one = const_f32(b, 1);
    for (u32 k = 0; k < 4; k++) store(b, access(b, pof, outer, {const_u32(b, k)}), one);
    for (u32 k = 0; k < 2; k++) store(b, access(b, pof, inner, {const_u32(b, k)}), one);
    op0(b, OpReturn);
    op0(b, OpFunctionEnd);

    // ---- tessellation evaluation: the four corners ----
    u32 tes = id(b);
    op0(b, OpFunction, {b->t_void, tes, 0, ft});
    label(b, id(b));
    u32 vi[3];
    rect_order(b, piv4, te_pos, vi);
    u32 tc = load(b, b->t_vec[3], coord);
    u32 u = extract(b, f, tc, 0);
    u32 v = extract(b, f, tc, 1);
    for (u32 l = 0; l < 32; l++) {
        if (tes_in[l] == 0) continue;
        u32 a = load(b, v4, access(b, piv4, tes_in[l], {vi[0]}));
        u32 c = load(b, v4, access(b, piv4, tes_in[l], {vi[1]}));
        u32 d = load(b, v4, access(b, piv4, tes_in[l], {vi[2]}));
        store(b, tes_out[l], corner4(b, v4, a, c, d, u, v));
    }
    {
        u32 a = load(b, v4, access(b, piv4, te_pos, {vi[0]}));
        u32 c = load(b, v4, access(b, piv4, te_pos, {vi[1]}));
        u32 d = load(b, v4, access(b, piv4, te_pos, {vi[2]}));
        store(b, out_pos, corner4(b, v4, a, c, d, u, v));
        u32 pf = type_ptr(b, SC_Input, f);
        u32 po = type_ptr(b, SC_Output, f);
        for (u32 k = 0; k < SYS_CLIP_PLANES; k++) {
            u32 ca = load(b, f, access(b, pf, te_cd, {vi[0], const_u32(b, k)}));
            u32 cc = load(b, f, access(b, pf, te_cd, {vi[1], const_u32(b, k)}));
            u32 cdd = load(b, f, access(b, pf, te_cd, {vi[2], const_u32(b, k)}));
            u32 ab = arith(b, OpFMul, f, arith(b, OpFSub, f, cc, ca), u);
            u32 ac = arith(b, OpFMul, f, arith(b, OpFSub, f, cdd, ca), v);
            u32 dst = access(b, po, out_cd, {const_u32(b, k)});
            store(b, dst, arith(b, OpFAdd, f, ca, arith(b, OpFAdd, f, ab, ac)));
        }
    }
    op0(b, OpReturn);
    op0(b, OpFunctionEnd);

    entry_point(b, 1, tcs, tcs_interface); // TessellationControl
    entry_point(b, 2, tes, tes_interface); // TessellationEvaluation
    emit(&b->exec_modes, OpExecutionMode, {tcs, 26, 3}); // OutputVertices 3
    emit(&b->exec_modes, OpExecutionMode, {tes, 24});    // Quads
    emit(&b->exec_modes, OpExecutionMode, {tes, 1});     // SpacingEqual
    emit(&b->exec_modes, OpExecutionMode, {tes, 4});     // VertexOrderCw
    tcs_interface.free_all();
    tes_interface.free_all();
    Array<u32> words = builder_finish(b);
    builder_destroy(b);
    return words;
}

} // namespace xenos
