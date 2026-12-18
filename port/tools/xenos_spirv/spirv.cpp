// The SPIR-V module builder (spirv.h).
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "spirv.h"

namespace xenos {

void builder_init(Builder *b) {
    b->t_void = type_get(b, OpTypeVoid);
    b->t_bool = type_get(b, OpTypeBool);
    b->t_int = type_get(b, OpTypeInt, {32, 1});
    b->t_uint = type_get(b, OpTypeInt, {32, 0});
    b->t_float = type_get(b, OpTypeFloat, {32});
    b->t_vec[1] = b->t_float;
    b->t_uvec[1] = b->t_uint;
    b->t_ivec[1] = b->t_int;
    b->t_bvec[1] = b->t_bool;
    for (u32 n = 2; n <= 4; n++) {
        b->t_vec[n] = type_get(b, OpTypeVector, {b->t_float, n});
        b->t_uvec[n] = type_get(b, OpTypeVector, {b->t_uint, n});
        b->t_ivec[n] = type_get(b, OpTypeVector, {b->t_int, n});
        b->t_bvec[n] = type_get(b, OpTypeVector, {b->t_bool, n});
    }
    b->glsl = id(b);
    Array<u32> ws = str_words(S("GLSL.std.450"));
    u32 head[1] = {b->glsl};
    emitv(&b->imports, OpExtInstImport, head, ws);
    ws.free_all();
}

void builder_destroy(Builder *b) {
    b->capabilities.free_all(); b->extensions.free_all(); b->imports.free_all(); b->memory_model.free_all();
    b->entry_points.free_all(); b->exec_modes.free_all(); b->debug.free_all(); b->annotations.free_all();
    b->globals.free_all(); b->fn_vars.free_all(); b->body.free_all(); b->funcs.free_all();
    b->types.free_all(); b->consts.free_all();
}

u32 type_get(Builder *b, Op op, Ids args) {
    Type_Key k = {};
    k.op = op;
    TOOL_CHECK(args.n <= 8, "type operands");
    for (isize i = 0; i < args.n; i++) k.a[i] = args.p[i];
    if (u32 *v = b->types.find(k)) return *v;
    u32 r = id(b);
    u32 head[1] = {r};
    emitv(&b->globals, op, head, args);
    b->types.set(k, r);
    return r;
}

u32 type_array(Builder *b, u32 elem, u32 n, u32 stride) {
    Type_Key k = {};
    k.op = OpTypeArray;
    k.a[0] = elem;
    k.a[1] = n;
    k.a[2] = stride;
    if (u32 *v = b->types.find(k)) return *v;
    u32 r = id(b);
    u32 len = const_u32(b, n);
    emit(&b->globals, OpTypeArray, {r, elem, len});
    if (stride != 0) emit(&b->annotations, OpDecorate, {r, (u32)Dec_ArrayStride, stride});
    b->types.set(k, r);
    return r;
}

u32 type_struct(Builder *b, Ids members) {
    u32 r = id(b);
    u32 head[1] = {r};
    emitv(&b->globals, OpTypeStruct, head, members);
    return r;
}

u32 const_scalar(Builder *b, u32 t, u32 v) {
    Const_Key k = {};
    k.type = t;
    k.n = 1;
    k.v[0] = v;
    if (u32 *c = b->consts.find(k)) return *c;
    u32 r = id(b);
    emit(&b->globals, OpConstant, {t, r, v});
    b->consts.set(k, r);
    return r;
}

u32 const_bool(Builder *b, bool v) {
    Const_Key k = {};
    k.type = b->t_bool;
    k.n = 1;
    k.v[0] = v ? 1 : 0;
    if (u32 *c = b->consts.find(k)) return *c;
    u32 r = id(b);
    emit(&b->globals, v ? OpConstantTrue : OpConstantFalse, {b->t_bool, r});
    b->consts.set(k, r);
    return r;
}

u32 const_composite(Builder *b, u32 t, Ids parts) {
    if (parts.n > 4) {
        u32 r = id(b);
        u32 head[2] = {t, r};
        emitv(&b->globals, OpConstantComposite, head, parts);
        return r;
    }
    Const_Key k = {};
    k.type = t;
    k.n = (u32)parts.n | 0x100;
    for (isize i = 0; i < parts.n; i++) k.v[i] = parts.p[i];
    if (u32 *c = b->consts.find(k)) return *c;
    u32 r = id(b);
    u32 head[2] = {t, r};
    emitv(&b->globals, OpConstantComposite, head, parts);
    b->consts.set(k, r);
    return r;
}

u32 const_vec4(Builder *b, float x, float y, float z, float w) {
    u32 cx = const_f32(b, x);
    u32 cy = const_f32(b, y);
    u32 cz = const_f32(b, z);
    u32 cw = const_f32(b, w);
    return const_composite(b, b->t_vec[4], {cx, cy, cz, cw});
}

u32 const_vec4_bits(Builder *b, const u32 v[4]) {
    u32 c0 = const_f32_bits(b, v[0]);
    u32 c1 = const_f32_bits(b, v[1]);
    u32 c2 = const_f32_bits(b, v[2]);
    u32 c3 = const_f32_bits(b, v[3]);
    return const_composite(b, b->t_vec[4], {c0, c1, c2, c3});
}

u32 const_splat(Builder *b, int n, float v) {
    if (n == 1) return const_f32(b, v);
    u32 c = const_f32(b, v);
    u32 parts[4] = {c, c, c, c};
    return const_composite(b, b->t_vec[n], Ids(parts, n));
}

u32 const_usplat(Builder *b, int n, u32 v) {
    if (n == 1) return const_u32(b, v);
    u32 c = const_u32(b, v);
    u32 parts[4] = {c, c, c, c};
    return const_composite(b, b->t_uvec[n], Ids(parts, n));
}

// a specialization constant with its SpecId
u32 spec_u32(Builder *b, u32 spec_id, u32 default_value) {
    u32 r = id(b);
    emit(&b->globals, OpSpecConstant, {b->t_uint, r, default_value});
    emit(&b->annotations, OpDecorate, {r, (u32)Dec_SpecId, spec_id});
    return r;
}

u32 spec_bool(Builder *b, u32 spec_id, bool default_value) {
    u32 r = id(b);
    emit(&b->globals, default_value ? OpSpecConstantTrue : OpSpecConstantFalse, {b->t_bool, r});
    emit(&b->annotations, OpDecorate, {r, (u32)Dec_SpecId, spec_id});
    return r;
}

void capability(Builder *b, u32 c) {
    for (isize i = 0; i < b->capabilities.len; i += 2)
        if (b->capabilities[i + 1] == c) return;
    emit(&b->capabilities, OpCapability, {c});
}

void name(Builder *b, u32 target, Str s) {
    Array<u32> ws = str_words(s);
    b->debug.push((u32)(2 + ws.len) << 16 | (u32)OpName);
    b->debug.push(target);
    b->debug.append(ws);
    ws.free_all();
}

void member_name(Builder *b, u32 t, u32 member, Str s) {
    Array<u32> ws = str_words(s);
    b->debug.push((u32)(3 + ws.len) << 16 | (u32)OpMemberName);
    b->debug.push(t);
    b->debug.push(member);
    b->debug.append(ws);
    ws.free_all();
}

u32 global_var(Builder *b, Storage_Class sc, u32 t) {
    u32 r = id(b);
    u32 pt = type_ptr(b, sc, t);
    emit(&b->globals, OpVariable, {pt, r, (u32)sc});
    return r;
}

u32 global_var_init(Builder *b, Storage_Class sc, u32 t, u32 init) {
    u32 r = id(b);
    u32 pt = type_ptr(b, sc, t);
    emit(&b->globals, OpVariable, {pt, r, (u32)sc, init});
    return r;
}

u32 local_var(Builder *b, u32 t, u32 init) {
    u32 r = id(b);
    u32 pt = type_ptr(b, SC_Function, t);
    if (init != 0) emit(&b->fn_vars, OpVariable, {pt, r, (u32)SC_Function, init});
    else emit(&b->fn_vars, OpVariable, {pt, r, (u32)SC_Function});
    return r;
}

Array<u32> builder_finish(Builder *b) {
    u32 version = b->version != 0 ? b->version : SPIRV_VERSION_1_6;
    if (version < SPIRV_VERSION_1_6) {
        // DemoteToHelperInvocation is core in 1.6, SPV_EXT_demote_to_helper_invocation before
        for (isize i = 0; i < b->capabilities.len; i += 2) {
            if (b->capabilities[i + 1] == 5379) {
                Array<u32> ws = str_words(S("SPV_EXT_demote_to_helper_invocation"));
                emitv(&b->extensions, OpExtension, Ids(), ws);
                ws.free_all();
            }
        }
    }
    Array<u32> out = {};
    u32 head[5] = {0x07230203, version, 0x00080001 /* generator: none registered */, b->bound + 1, 0};
    out.append(head, 5);
    out.append(b->capabilities);
    out.append(b->extensions);
    out.append(b->imports);
    out.append(b->memory_model);
    out.append(b->entry_points);
    out.append(b->exec_modes);
    out.append(b->debug);
    out.append(b->annotations);
    out.append(b->globals);
    out.append(b->body);
    out.append(b->funcs);
    return out;
}

Helper helper_begin(Builder *b, u32 ret, Ids param_types) {
    Helper h = {};
    Array<u32> ft_args = {};
    ft_args.push(ret);
    ft_args.append(param_types.p, param_types.n);
    u32 ft = type_get(b, OpTypeFunction, ft_args);
    ft_args.free_all();
    h.saved_body = b->body;
    h.saved_open = b->block_open;
    b->body = b->funcs;
    h.id = id(b);
    op0(b, OpFunction, {ret, h.id, 0, ft});
    for (isize i = 0; i < param_types.n; i++) {
        h.params[i] = id(b);
        op0(b, OpFunctionParameter, {param_types.p[i], h.params[i]});
    }
    label(b, id(b));
    return h;
}

u32 helper_var(Builder *b, u32 t) {
    u32 r = id(b);
    u32 pt = type_ptr(b, SC_Function, t);
    op0(b, OpVariable, {pt, r, (u32)SC_Function});
    return r;
}

void helper_end(Builder *b, Helper *h) {
    op0(b, OpFunctionEnd);
    b->funcs = b->body;
    b->body = h->saved_body;
    b->block_open = h->saved_open;
}

} // namespace xenos
