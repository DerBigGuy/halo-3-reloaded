// Xenos microcode -> SPIR-V 1.6 (Vulkan 1.3). Semantics follow Xenia's SpirvShaderTranslator (3-Clause BSD); the
// structure is our own: every value is a vec4 (scalar results are splat), registers are a Function array; control
// flow with labels becomes nested selections and loops where the program has their shapes (structure_walk), else it
// runs in a `loop { switch (pc) }` like Xenia; straight-line programs need no loop at all.
//
// Ids are allocated as the code is emitted: where two arguments of a call both emit (or allocate an id), they are
// evaluated into locals first, in the order the module defines (tool.h). Braced lists evaluate in order.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "translate.h"

namespace xenos {

static void emit_cf(T *t, Cf *cf, isize ci);
static u32 vector_op(T *t, Alu *a, const u32 s[3]);
static u32 scalar_op(T *t, Alu *a);

static const float FLT_MAX_F = 3.4028234663852886e38f;
static inline float inf_f() { return bits_f32(0x7f800000); }

// ---- declarations ----

static u32 ubo(T *t, u32 binding, const char *block_name, Ids members, const u32 *offsets, const char *const *names) {
    Builder *b = &t->b;
    u32 st = type_struct(b, members);
    decorate(b, st, Dec_Block);
    for (isize i = 0; i < members.n; i++) {
        member_decorate(b, st, (u32)i, Dec_Offset, {offsets[i]});
        member_name(b, st, (u32)i, S(names[i]));
    }
    name(b, st, S(block_name));
    u32 v = global_var(b, SC_Uniform, st);
    decorate(b, v, Dec_DescriptorSet, {SET_CONSTANTS});
    decorate(b, v, Dec_Binding, {binding});
    t->interface.push(v);
    return v;
}

static void declare_uniforms(T *t) {
    Builder *b = &t->b;
    if (!t->abi6) {
        u32 a4_256 = type_array(b, t->t_v4, 256, 16);
        static const u32 off[1] = {0};
        static const char *const nm[1] = {"c"};
        t->u_float = ubo(t, t->stage == Stage_Vertex ? BINDING_FLOAT_VS : BINDING_FLOAT_PS,
                         t->stage == Stage_Vertex ? "XeFloatVS" : "XeFloatPS", {a4_256}, off, nm);
    }
    u32 uv4 = b->t_uvec[4];
    {
        u32 m0 = type_array(b, uv4, 2, 16);
        u32 m1 = type_array(b, uv4, 8, 16);
        static const u32 off[2] = {0, 32};
        static const char *const nm[2] = {"b", "i"};
        t->u_bl = ubo(t, BINDING_BOOL_LOOP, "XeBoolLoop", {m0, m1}, off, nm);
    }
    {
        u32 m0 = type_array(b, uv4, 48, 16);
        u32 m1 = type_array(b, uv4, 32, 16);
        static const u32 off[2] = {0, 768};
        static const char *const nm[2] = {"f", "derived"};
        t->u_fetch = ubo(t, BINDING_FETCH, "XeFetch", {m0, m1}, off, nm);
    }
    u32 mem4 = type_array(b, uv4, 4, 16);
    {
        u32 clip = type_array(b, t->t_v4, SYS_CLIP_PLANES, 16);
        static const char *const nm[10] = {"ndc_scale", "ndc_offset", "pixel_scale", "alpha_test", "color_exp_bias",
                                           "memexport", "point", "vertex", "tessellation", "clip_planes"};
        t->u_sys = ubo(t, BINDING_SYSTEM, "XeSystem",
                       {t->t_v4, t->t_v4, t->t_v4, uv4, t->t_v4, mem4, t->t_v4, uv4, t->t_v4, clip}, SYS_MEMBER_OFFSETS, nm);
    }
    if (t->stage == Stage_Vertex && t->p->vfetch_count > 0) {
        u32 m0 = type_array(b, uv4, 16, 16);
        u32 m1 = type_array(b, uv4, 32, 16);
        u32 m2 = type_array(b, uv4, 32, 16);
        u32 m3 = type_array(b, t->t_v4, 32, 16);
        static const u32 off[4] = {0, 256, 768, 1280};
        static const char *const nm[4] = {"stream", "element", "unpack", "denominator"};
        t->u_vf = ubo(t, BINDING_VERTEX_FETCH, "XeVertexFetch", {m0, m1, m2, m3}, off, nm);
    }
}

// ABI 7: set 2's storage buffers, the vertex streams a vertex shader fetches from (read-only) and the memexport
// destinations; both arrays of XeWords { uint d[]; } indexed by a dynamically uniform stream / entry index.
static void declare_memory_views(T *t) {
    Builder *b = &t->b;
    capability(b, 30); // StorageBufferArrayDynamicIndexing
    u32 words = type_get(b, OpTypeRuntimeArray, {t->t_u});
    decorate(b, words, Dec_ArrayStride, {4});
    u32 w = type_struct(b, {words});
    decorate(b, w, Dec_Block);
    member_decorate(b, w, 0, Dec_Offset, {0});
    name(b, w, S("XeWords"));
    t->t_sb_word = type_ptr(b, SC_StorageBuffer, t->t_u);
    if (t->stage == Stage_Vertex && t->p->vfetch_count > 0) {
        u32 at = type_array(b, w, MEMORY_STREAMS);
        t->v_streams = global_var(b, SC_StorageBuffer, at);
        decorate(b, t->v_streams, Dec_DescriptorSet, {SET_MEMORY});
        decorate(b, t->v_streams, Dec_Binding, {BINDING_STREAMS});
        decorate(b, t->v_streams, Dec_NonWritable);
        name(b, t->v_streams, S("xe_vertex_streams"));
        t->interface.push(t->v_streams);
    }
    if (t->p->memexport) {
        u32 at = type_array(b, w, MEMORY_EXPORTS);
        t->v_exports = global_var(b, SC_StorageBuffer, at);
        decorate(b, t->v_exports, Dec_DescriptorSet, {SET_MEMORY});
        decorate(b, t->v_exports, Dec_Binding, {BINDING_EXPORTS});
        name(b, t->v_exports, S("xe_memexport_buffers"));
        t->interface.push(t->v_exports);
    }
}

static void declare_push_constants(T *t) {
    Builder *b = &t->b;
    u32 st = type_struct(b, {b->t_uvec[2], t->t_u, t->t_u, t->t_u, t->t_u, t->t_u, t->t_u});
    decorate(b, st, Dec_Block);
    static const char *const names[7] = {"arena_bda", "vs_chunk_table_off", "ps_chunk_table_off", "vs_tex_table_off",
                                         "ps_tex_table_off", "vs_samp_table_off", "ps_samp_table_off"};
    for (u32 i = 0; i < 7; i++) {
        member_decorate(b, st, i, Dec_Offset, {PUSH_MEMBER_OFFSETS[i]});
        member_name(b, st, i, S(names[i]));
    }
    name(b, st, S("XePush"));
    t->u_push = global_var(b, SC_PushConstant, st);
    t->interface.push(t->u_push);
    t->t_row_ptr = type_ptr(b, SC_PhysicalStorageBuffer, t->t_v4);
    t->t_address_sum = type_struct(b, {t->t_u, t->t_u});
}

u32 push_load(T *t, Push_Member member, u32 ty) {
    Builder *b = &t->b;
    u32 pt = type_ptr(b, SC_PushConstant, ty);
    u32 m = const_u32(b, (u32)member);
    return load(b, ty, access(b, pt, t->u_push, {m}));
}

u32 stage_table_offset(T *t, Push_Member vs_member) {
    Push_Member member = t->stage == Stage_Pixel ? (Push_Member)((u32)vs_member + 1) : vs_member;
    return push_load(t, member, t->t_u);
}

u32 arena_load(T *t, u32 offset, u32 ty, u32 ptr_ty, u32 alignment) {
    Builder *b = &t->b;
    u32 base = push_load(t, Push_Arena_BDA, b->t_uvec[2]);
    u32 sum = op1(b, OpIAddCarry, t->t_address_sum, {extract(b, t->t_u, base, 0), offset});
    u32 lo = extract(b, t->t_u, sum, 0);
    u32 hi = op1(b, OpIAdd, t->t_u, {extract(b, t->t_u, base, 1), extract(b, t->t_u, sum, 1)});
    u32 ptr = bitcast(b, ptr_ty, op1(b, OpCompositeConstruct, b->t_uvec[2], {lo, hi}));
    return op1(b, OpLoad, ty, {ptr, 2, alignment}); // Aligned
}

static u32 load_float_row(T *t, u32 reg) {
    Builder *b = &t->b;
    u32 u = t->t_u;
    u32 chunk = op1(b, OpShiftRightLogical, u, {reg, const_u32(b, 2)});
    u32 word_index = op1(b, OpShiftRightLogical, u, {chunk, const_u32(b, 1)});
    u32 word_offset = op1(b, OpShiftLeftLogical, u, {word_index, const_u32(b, 2)});
    u32 table_offset = stage_table_offset(t, Push_VS_Chunk_Table);
    u32 word = arena_load(t, op1(b, OpIAdd, u, {table_offset, word_offset}), u, t->t_word_ptr, 4);
    u32 half = op1(b, OpBitwiseAnd, u, {chunk, const_u32(b, 1)});
    u32 shift = op1(b, OpShiftLeftLogical, u, {half, const_u32(b, 4)});
    u32 chunk_id = op1(b, OpBitwiseAnd, u, {op1(b, OpShiftRightLogical, u, {word, shift}), const_u32(b, 0xffff)});
    u32 chunk_offset = op1(b, OpShiftLeftLogical, u, {chunk_id, const_u32(b, 6)});
    u32 row = op1(b, OpBitwiseAnd, u, {reg, const_u32(b, 3)});
    u32 row_offset = op1(b, OpShiftLeftLogical, u, {row, const_u32(b, 4)});
    return arena_load(t, op1(b, OpIAdd, u, {chunk_offset, row_offset}), t->t_v4, t->t_row_ptr, 16);
}

u32 sys_vec4(T *t, Sys m) {
    Builder *b = &t->b;
    if (t->abi6) t->meta.module_meta.system_rows |= 1u << sys_row(m);
    u32 pt = type_ptr(b, SC_Uniform, t->t_v4);
    u32 c = const_u32(b, (u32)m);
    return load(b, t->t_v4, access(b, pt, t->u_sys, {c}));
}

u32 sys_uvec4(T *t, Sys m) {
    Builder *b = &t->b;
    if (t->abi6) t->meta.module_meta.system_rows |= 1u << sys_row(m);
    u32 pt = type_ptr(b, SC_Uniform, b->t_uvec[4]);
    u32 c = const_u32(b, (u32)m);
    return load(b, b->t_uvec[4], access(b, pt, t->u_sys, {c}));
}

// A dword of a uvec4 array in a UBO, with a constant dword index inside the member.
u32 ubo_dword(T *t, u32 v, u32 member, u32 dw) {
    Builder *b = &t->b;
    if (t->abi6 && v == t->u_fetch) {
        u32 row = (member == 0 ? 0 : 48) + (dw >> 2);
        t->meta.module_meta.fetch_rows[row >> 5] |= 1u << (row & 31);
    }
    u32 pt = type_ptr(b, SC_Uniform, t->t_u);
    return load(b, t->t_u, access(b, pt, v, {const_u32(b, member), const_u32(b, dw >> 2), const_u32(b, dw & 3)}));
}

// ---- operands ----

u32 reg_ptr(T *t, u32 reg, bool rel) {
    Builder *b = &t->b;
    if (!rel && t->v_regs.len > 0) return t->v_regs[tmin(reg, t->n_regs - 1)];
    u32 idx = const_u32(b, reg);
    if (rel) {
        u32 al = extract(b, t->t_i, load(b, b->t_ivec[4], t->v_al), 0);
        u32 i = op1(b, OpIAdd, t->t_i, {bitcast(b, t->t_i, idx), al});
        idx = bitcast(b, t->t_u, ext(b, t->t_i, GLSL_SClamp, {i, const_i32(b, 0), const_i32(b, (i32)t->n_regs - 1)}));
    } else if (reg >= t->n_regs) {
        idx = const_u32(b, t->n_regs - 1); // out of the declared range (never reached by retail code)
    }
    return access(b, t->t_pf_v4, t->v_r, {idx});
}

static u32 shuffle(T *t, u32 v, const u8 swz[4]) {
    if (swizzle_is_identity(swz)) return v;
    return op1(&t->b, OpVectorShuffle, t->t_v4, {v, v, (u32)swz[0], (u32)swz[1], (u32)swz[2], (u32)swz[3]});
}

u32 load_operand_raw(T *t, const Operand *o) {
    Builder *b = &t->b;
    if (o->is_temp) return load(b, t->t_v4, reg_ptr(t, o->reg, o->rel != 0));
    if (o->rel == 0) {
        if (u32 *c = t->defs.find(o->reg)) return *c;
        if (t->abi6) {
            t->meta.module_meta.direct_float_mask[o->reg >> 5] |= 1u << (o->reg & 31);
            return load_float_row(t, const_u32(b, o->reg));
        }
        u32 pt = type_ptr(b, SC_Uniform, t->t_v4);
        return load(b, t->t_v4, access(b, pt, t->u_float, {const_u32(b, 0), const_u32(b, o->reg)}));
    }
    u32 base;
    if (o->rel == 2) base = load(b, t->t_i, t->v_a0);
    else base = extract(b, t->t_i, load(b, b->t_ivec[4], t->v_al), 0);
    u32 i = op1(b, OpIAdd, t->t_i, {base, const_i32(b, (i32)o->reg)});
    u32 idx = bitcast(b, t->t_u, ext(b, t->t_i, GLSL_SClamp, {i, const_i32(b, 0), const_i32(b, 255)}));
    if (t->abi6) {
        t->meta.module_meta.relative_hi_exclusive = 256;
        return load_float_row(t, idx);
    }
    u32 pt = type_ptr(b, SC_Uniform, t->t_v4);
    return load(b, t->t_v4, access(b, pt, t->u_float, {const_u32(b, 0), idx}));
}

static u32 modifiers(T *t, u32 v, const Operand *o) {
    u32 r = v;
    if (o->abs) r = ext(&t->b, t->t_v4, GLSL_FAbs, {r});
    if (o->negate) r = op1(&t->b, OpFNegate, t->t_v4, {r});
    return r;
}

static u32 operand(T *t, const Operand *o) { return modifiers(t, shuffle(t, load_operand_raw(t, o), o->swizzle), o); }

// scalar component k of the operand's swizzle (scalar ops: k 0 = `a`, 1 = `b`)
static u32 operand_scalar(T *t, u32 raw, const Operand *o, int k) {
    Builder *b = &t->b;
    u32 s = extract(b, t->t_f, raw, (u32)o->swizzle[k]);
    if (o->abs) s = ext(b, t->t_f, GLSL_FAbs, {s});
    if (o->negate) s = op1(b, OpFNegate, t->t_f, {s});
    return s;
}

u32 splat4(T *t, u32 s) { return op1(&t->b, OpCompositeConstruct, t->t_v4, {s, s, s, s}); }

// Xenos multiplication: 0 * anything (including inf / NaN) = 0
static u32 xmul(T *t, int n, u32 a, u32 x, bool exact = true) {
    Builder *b = &t->b;
    u32 ty = b->t_vec[n];
    u32 prod = arith(b, OpFMul, ty, a, x);
    if (!exact) return prod;
    u32 mn = ext(b, ty, GLSL_NMin, {ext(b, ty, GLSL_FAbs, {a}), ext(b, ty, GLSL_FAbs, {x})});
    u32 z = op1(b, OpFOrdEqual, b->t_bvec[n], {mn, const_splat(b, n, 0)});
    return select(b, ty, z, const_splat(b, n, 0), prod);
}

static u32 cmp_select(T *t, int n, Op op, u32 x, u32 y, u32 if_true, u32 if_false) {
    Builder *b = &t->b;
    return select(b, b->t_vec[n], op1(b, op, b->t_bvec[n], {x, y}), if_true, if_false);
}

static void demote(T *t, u32 cond) {
    if (t->model != Model_Fragment) return;
    Builder *b = &t->b;
    capability(b, 5379); // DemoteToHelperInvocation
    If f = if_begin(b, cond);
    if (t->p->memexport) memexport_flush(t);
    op0(b, OpDemoteToHelperInvocation);
    if_end(b, f);
}

// ---- control flow ----

static u32 bool_constant(T *t, u32 index) {
    Builder *b = &t->b;
    if (t->abi6) t->meta.module_meta.bool_mask[index >> 5] |= 1u << (index & 31);
    u32 w = ubo_dword(t, t->u_bl, 0, index >> 5);
    u32 bit = op1(b, OpBitwiseAnd, t->t_u, {w, const_u32(b, 1u << (index & 31))});
    return op1(b, OpINotEqual, t->t_b, {bit, const_u32(b, 0)});
}

static u32 loop_constant(T *t, u32 id_) {
    if (u32 *c = t->int_defs.find(id_)) return *c;
    if (t->abi6) t->meta.module_meta.loop_mask |= 1u << id_;
    return ubo_dword(t, t->u_bl, 1, id_);
}

static u32 condition(T *t, Cf *cf) {
    Builder *b = &t->b;
    switch (cf->op) {
    case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End: {
        u32 c = bool_constant(t, cf->bool_index);
        return cf->condition ? c : op1(b, OpLogicalNot, t->t_b, {c});
    }
    case Cf_Cond_Exec_Pred: case Cf_Cond_Exec_Pred_End: {
        u32 p = load(b, t->t_b, t->v_pred);
        return cf->condition ? p : op1(b, OpLogicalNot, t->t_b, {p});
    }
    case Cf_Cond_Jmp: case Cf_Cond_Call: {
        if (cf->unconditional) return 0;
        if (cf->predicated) {
            u32 p = load(b, t->t_b, t->v_pred);
            return cf->condition ? p : op1(b, OpLogicalNot, t->t_b, {p});
        }
        u32 c = bool_constant(t, cf->bool_index);
        return cf->condition ? c : op1(b, OpLogicalNot, t->t_b, {c});
    }
    default:
        return 0;
    }
}

static void goto_pc(T *t, u32 target) {
    Builder *b = &t->b;
    store(b, t->v_pc, const_i32(b, (i32)target));
    branch(b, t->l_continue);
}

static void end_program(T *t) { branch(&t->b, t->p->has_labels ? t->l_sw_merge : t->l_end); }

// ---- instructions ----

// An instruction's predicate: whether it has one, and the p0 value it runs on.
bool instr_predicate(const Instr *in, bool *condition) {
    switch (in->kind) {
    case Instr_Alu: *condition = in->alu.pred_condition; return in->alu.predicated;
    case Instr_Vfetch: *condition = in->vf.pred_condition; return in->vf.predicated;
    case Instr_Tfetch: *condition = in->tf.pred_condition; return in->tf.predicated;
    }
    *condition = false;
    return false;
}

// Whether an instruction may write p0 (setp*, vector or scalar).
bool instr_writes_predicate(const Instr *in) {
    if (in->kind != Instr_Alu) return false;
    const Alu *a = &in->alu;
    if (a->vec_op >= Vec_Setp_Eq_Push && a->vec_op <= Vec_Setp_Ge_Push) return true;
    switch (a->sca_op) {
    case Sca_Setp_Eq: case Sca_Setp_Ne: case Sca_Setp_Gt: case Sca_Setp_Ge: case Sca_Setp_Inv: case Sca_Setp_Pop:
    case Sca_Setp_Clr: case Sca_Setp_Rstr:
        return true;
    default:
        return false;
    }
}

static void emit_alu(T *t, Alu *a);

static void emit_instr_body(T *t, Instr *in) {
    switch (in->kind) {
    case Instr_Alu: emit_alu(t, &in->alu); break;
    case Instr_Vfetch: emit_vfetch(t, in); break;
    case Instr_Tfetch: emit_tfetch(t, in); break;
    }
}

// The instructions of an exec in order. A run of instructions predicated on the same p0 value shares one selection
// (p0 read once, as each would read it): the run ends after an instruction that may write p0, so every instruction
// still sees the value it would have seen.
static void emit_instrs(T *t, isize first, isize count) {
    isize k = 0;
    while (k < count) {
        Instr *in = &t->p->instrs[first + k];
        bool cond;
        bool predicated = instr_predicate(in, &cond);
        if (!predicated) {
            emit_instr_body(t, in);
            k += 1;
        } else {
            Builder *b = &t->b;
            u32 p = load(b, t->t_b, t->v_pred);
            If f = if_begin(b, cond ? p : op1(b, OpLogicalNot, t->t_b, {p}));
            while (k < count) {
                Instr *run = &t->p->instrs[first + k];
                bool c2;
                bool p2 = instr_predicate(run, &c2);
                if (!p2 || c2 != cond) break;
                emit_instr_body(t, run);
                k += 1;
                if (instr_writes_predicate(run) || t->err.n != 0) break;
            }
            if_end(&t->b, f);
        }
        if (t->err.n != 0) return;
    }
}

// write `value` into the components of `mask` of the vec4 behind ptr
void store_masked(T *t, u32 ptr, u32 value, u32 mask) {
    Builder *b = &t->b;
    if (mask == 0) return;
    if (mask == 0xf) {
        store(b, ptr, value);
        return;
    }
    u32 old = load(b, t->t_v4, ptr);
    u32 sel[4];
    for (u32 k = 0; k < 4; k++) sel[k] = (mask & (1u << k)) != 0 ? 4 + k : k;
    store(b, ptr, op1(b, OpVectorShuffle, t->t_v4, {old, value, sel[0], sel[1], sel[2], sel[3]}));
}

static u32 saturate(T *t, u32 v) {
    return ext(&t->b, t->t_v4, GLSL_NClamp, {v, const_splat(&t->b, 4, 0), const_splat(&t->b, 4, 1)});
}

static u32 export_ptr(T *t, u32 reg) {
    Builder *b = &t->b;
    if (reg == EXPORT_ADDRESS) return t->p->memexport ? t->v_ea : 0;
    if (reg >= EXPORT_DATA0 && reg <= EXPORT_DATA0 + 4)
        return t->p->memexport ? access(b, t->t_pf_v4, t->v_em, {const_u32(b, reg - EXPORT_DATA0)}) : 0;
    switch (t->model) {
    case Model_Vertex: case Model_Tess_Eval:
        if (reg < 16) return access(b, t->t_pf_v4, t->v_o, {const_u32(b, reg)});
        if (reg == EXPORT_VS_POSITION) return t->v_opos;
        if (reg == EXPORT_VS_POINT_SIZE) {
            t->meta.point_size = true;
            return t->v_opts;
        }
        break;
    case Model_Fragment:
        if (reg < 4) {
            t->meta.color_outputs |= 1u << reg;
            return access(b, t->t_pf_v4, t->v_oc, {const_u32(b, reg)});
        }
        if (reg == EXPORT_PS_DEPTH) {
            t->meta.depth_output = true;
            return t->v_odepth;
        }
        break;
    case Model_Compute:
        break;
    }
    return 0;
}

static void emit_alu(T *t, Alu *a) {
    Builder *b = &t->b;
    // all sources are read before any result is written (co-issue)
    int nv = (int)vec_op_operands[a->vec_op];
    u32 vm = alu_vec_result_mask(a);
    u32 sm = alu_sca_result_mask(a);
    u32 c0 = alu_const0_mask(a);
    u32 c1 = alu_const1_mask(a);
    bool vec_state = a->vec_op == Vec_Max_A || (a->vec_op >= Vec_Setp_Eq_Push && a->vec_op <= Vec_Setp_Ge_Push) ||
                     (a->vec_op >= Vec_Kill_Eq && a->vec_op <= Vec_Kill_Ne);
    u32 vres = 0;
    if (vm != 0 || vec_state) {
        u32 src[3] = {0, 0, 0};
        for (int i = 0; i < nv; i++) src[i] = operand(t, &a->vec_src[i]);
        vres = vector_op(t, a, src);
        if (vres != 0 && a->vec_clamp) vres = saturate(t, vres);
    }
    u32 sres = 0; // scalar result (float)
    if (a->sca_op != Sca_Retain_Prev) {
        sres = scalar_op(t, a);
        if (sres != 0) {
            store(b, t->v_ps, sres); // the previous scalar is the unclamped result (Xenia)
            if (a->sca_clamp) sres = ext(b, t->t_f, GLSL_NClamp, {sres, const_f32(b, 0), const_f32(b, 1)});
        }
    } else if (sm != 0) {
        sres = load(b, t->t_f, t->v_ps);
        if (a->sca_clamp) sres = ext(b, t->t_f, GLSL_NClamp, {sres, const_f32(b, 0), const_f32(b, 1)});
    }
    if (t->err.n != 0) return;
    if (a->is_export) {
        // the float constant holding a memexport stream constant (mad eA, r#, c_0100, c#: its last constant source),
        // for the device's XeSystem.memexport table
        if (a->vec_dest == EXPORT_ADDRESS && t->p->memexport) {
            for (int i = nv - 1; i >= 0; i--) {
                Operand *o = &a->vec_src[i];
                if (o->is_temp || o->rel != 0) continue;
                if (!array_contains(t->meta.memexport_streams, o->reg)) t->meta.memexport_streams.push(o->reg);
                break;
            }
        }
        u32 ptr = export_ptr(t, a->vec_dest);
        if (ptr == 0) return;
        if (vres != 0) store_masked(t, ptr, vres, vm);
        if (sres != 0 && sm != 0) store_masked(t, ptr, splat4(t, sres), sm);
        if (c0 != 0) store_masked(t, ptr, const_splat(b, 4, 0), c0);
        if (c1 != 0) store_masked(t, ptr, const_splat(b, 4, 1), c1);
        if (a->vec_dest >= EXPORT_DATA0 && a->vec_dest <= EXPORT_DATA0 + 4 && t->p->memexport) {
            u32 m = load(b, t->t_u, t->v_em_mask);
            store(b, t->v_em_mask, op1(b, OpBitwiseOr, t->t_u, {m, const_u32(b, 1u << (a->vec_dest - EXPORT_DATA0))}));
        }
        return;
    }
    if (vres != 0 && vm != 0) store_masked(t, reg_ptr(t, a->vec_dest, a->vec_dest_rel), vres, vm);
    if (sres != 0 && sm != 0) {
        u32 ptr = reg_ptr(t, a->sca_dest, a->sca_dest_rel);
        store_masked(t, ptr, splat4(t, sres), sm);
    }
}

static u32 vector_op(T *t, Alu *a, const u32 s[3]) {
    Builder *b = &t->b;
    u32 v4 = t->t_v4;
    u32 one4 = const_splat(b, 4, 1);
    u32 zero4 = const_splat(b, 4, 0);
    Slice<Float_Def> defs = t->meta.defs.slice();
    switch (a->vec_op) {
    case Vec_Add: return arith(b, OpFAdd, v4, s[0], s[1]);
    case Vec_Mul: return xmul(t, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1]));
    case Vec_Mad: return arith(b, OpFAdd, v4, xmul(t, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1])), s[2]);
    case Vec_Max: return cmp_select(t, 4, OpFOrdGreaterThanEqual, s[0], s[1], s[0], s[1]);
    case Vec_Min: return cmp_select(t, 4, OpFOrdLessThan, s[0], s[1], s[0], s[1]);
    case Vec_Seq: return cmp_select(t, 4, OpFOrdEqual, s[0], s[1], one4, zero4);
    case Vec_Sgt: return cmp_select(t, 4, OpFOrdGreaterThan, s[0], s[1], one4, zero4);
    case Vec_Sge: return cmp_select(t, 4, OpFOrdGreaterThanEqual, s[0], s[1], one4, zero4);
    case Vec_Sne: return cmp_select(t, 4, OpFUnordNotEqual, s[0], s[1], one4, zero4);
    case Vec_Frc: return ext(b, v4, GLSL_Fract, {s[0]});
    case Vec_Trunc: return ext(b, v4, GLSL_Trunc, {s[0]});
    case Vec_Floor: return ext(b, v4, GLSL_Floor, {s[0]});
    case Vec_Cnd_Eq: return cmp_select(t, 4, OpFOrdEqual, s[0], zero4, s[1], s[2]);
    case Vec_Cnd_Ge: return cmp_select(t, 4, OpFOrdGreaterThanEqual, s[0], zero4, s[1], s[2]);
    case Vec_Cnd_Gt: return cmp_select(t, 4, OpFOrdGreaterThan, s[0], zero4, s[1], s[2]);
    case Vec_Dp4: case Vec_Dp3: case Vec_Dp2_Add: {
        int n = a->vec_op == Vec_Dp4 ? 4 : (a->vec_op == Vec_Dp3 ? 3 : 2);
        u32 prod = xmul(t, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1]));
        u32 sum = extract(b, t->t_f, prod, 0);
        for (int k = 1; k < n; k++) sum = arith(b, OpFAdd, t->t_f, sum, extract(b, t->t_f, prod, (u32)k));
        if (a->vec_op == Vec_Dp2_Add) sum = arith(b, OpFAdd, t->t_f, sum, extract(b, t->t_f, s[2], 0));
        return splat4(t, sum);
    }
    case Vec_Cube: {
        // operand 0: x = src.z, y = src.w, z = src.x (Xenia ProcessVectorAluOperation kCube)
        u32 f = t->t_f;
        u32 x = extract(b, f, s[0], 2);
        u32 y = extract(b, f, s[0], 3);
        u32 z = extract(b, f, s[0], 0);
        u32 ax = ext(b, f, GLSL_FAbs, {x});
        u32 ay = ext(b, f, GLSL_FAbs, {y});
        u32 az = ext(b, f, GLSL_FAbs, {z});
        u32 nx = op1(b, OpFNegate, f, {x});
        u32 ny = op1(b, OpFNegate, f, {y});
        u32 nz = op1(b, OpFNegate, f, {z});
        u32 zf = const_f32(b, 0);
        u32 is_z = op1(b, OpLogicalAnd, t->t_b,
                       {op1(b, OpFOrdGreaterThanEqual, t->t_b, {az, ax}), op1(b, OpFOrdGreaterThanEqual, t->t_b, {az, ay})});
        u32 is_y = op1(b, OpFOrdGreaterThanEqual, t->t_b, {ay, ax});
        u32 zneg = op1(b, OpFOrdLessThan, t->t_b, {z, zf});
        u32 yneg = op1(b, OpFOrdLessThan, t->t_b, {y, zf});
        u32 xneg = op1(b, OpFOrdLessThan, t->t_b, {x, zf});
        // z major: (-y, z<0 ? -x : x, z, z<0 ? 5 : 4)
        u32 zr[4];
        zr[0] = ny;
        zr[1] = select(b, f, zneg, nx, x);
        zr[2] = z;
        {
            u32 c5 = const_f32(b, 5);
            u32 c4 = const_f32(b, 4);
            zr[3] = select(b, f, zneg, c5, c4);
        }
        // y major: (y<0 ? -z : z, x, y, y<0 ? 3 : 2)
        u32 yr[4];
        yr[0] = select(b, f, yneg, nz, z);
        yr[1] = x;
        yr[2] = y;
        {
            u32 c3 = const_f32(b, 3);
            u32 c2 = const_f32(b, 2);
            yr[3] = select(b, f, yneg, c3, c2);
        }
        // x major: (-y, x<0 ? z : -z, x, x<0 ? 1 : 0)
        u32 xr[4];
        xr[0] = ny;
        xr[1] = select(b, f, xneg, z, nz);
        xr[2] = x;
        xr[3] = select(b, f, xneg, const_f32(b, 1), zf);
        u32 r[4];
        for (int k = 0; k < 4; k++) r[k] = select(b, f, is_z, zr[k], select(b, f, is_y, yr[k], xr[k]));
        r[2] = arith(b, OpFMul, f, r[2], const_f32(b, 2));
        return op1(b, OpCompositeConstruct, v4, {r[0], r[1], r[2], r[3]});
    }
    case Vec_Max4: {
        u32 m = extract(b, t->t_f, s[0], 0);
        for (u32 k = 1; k < 4; k++) m = ext(b, t->t_f, GLSL_NMax, {m, extract(b, t->t_f, s[0], k)});
        return splat4(t, m);
    }
    case Vec_Setp_Eq_Push: case Vec_Setp_Ne_Push: case Vec_Setp_Gt_Push: case Vec_Setp_Ge_Push: {
        static const Op ops[4] = {OpFOrdEqual, OpFUnordNotEqual, OpFOrdGreaterThan, OpFOrdGreaterThanEqual};
        Op op = ops[(int)a->vec_op - (int)Vec_Setp_Eq_Push];
        u32 zf = const_f32(b, 0);
        u32 aw = extract(b, t->t_f, s[0], 3);
        u32 bw = extract(b, t->t_f, s[1], 3);
        store(b, t->v_pred, op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFOrdEqual, t->t_b, {aw, zf}), op1(b, op, t->t_b, {bw, zf})}));
        u32 ax = extract(b, t->t_f, s[0], 0);
        u32 bx = extract(b, t->t_f, s[1], 0);
        u32 c = op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFOrdEqual, t->t_b, {ax, zf}), op1(b, op, t->t_b, {bx, zf})});
        u32 cm1 = const_f32(b, -1);
        u32 sl = select(b, t->t_f, c, cm1, ax);
        u32 c1 = const_f32(b, 1);
        return splat4(t, arith(b, OpFAdd, t->t_f, sl, c1));
    }
    case Vec_Kill_Eq: case Vec_Kill_Gt: case Vec_Kill_Ge: case Vec_Kill_Ne: {
        static const Op ops[4] = {OpFOrdEqual, OpFOrdGreaterThan, OpFOrdGreaterThanEqual, OpFUnordNotEqual};
        u32 c = op1(b, OpAny, t->t_b, {op1(b, ops[(int)a->vec_op - (int)Vec_Kill_Eq], b->t_bvec[4], {s[0], s[1]})});
        demote(t, c);
        u32 c1 = const_f32(b, 1);
        u32 c0 = const_f32(b, 0);
        return splat4(t, select(b, t->t_f, c, c1, c0));
    }
    case Vec_Dst: {
        u32 ya = extract(b, t->t_f, s[0], 1);
        u32 yb = extract(b, t->t_f, s[1], 1);
        u32 y = xmul(t, 1, ya, yb);
        return op1(b, OpCompositeConstruct, v4, {const_f32(b, 1), y, extract(b, t->t_f, s[0], 2), extract(b, t->t_f, s[1], 3)});
    }
    case Vec_Max_A: {
        u32 w = extract(b, t->t_f, s[0], 3);
        u32 fl = ext(b, t->t_f, GLSL_Floor, {arith(b, OpFAdd, t->t_f, w, const_f32(b, 0.5f))});
        store(b, t->v_a0, op1(b, OpConvertFToS, t->t_i, {ext(b, t->t_f, GLSL_NClamp, {fl, const_f32(b, -256), const_f32(b, 255)})}));
        return cmp_select(t, 4, OpFOrdGreaterThanEqual, s[0], s[1], s[0], s[1]);
    }
    case Vec_Op30: case Vec_Op31:
        return 0;
    }
    return 0;
}

static u32 ps_load(T *t) { return load(&t->b, t->t_f, t->v_ps); }
static u32 sel(T *t, Op op, u32 x, u32 y, u32 tv, u32 fv) {
    return select(&t->b, t->t_f, op1(&t->b, op, t->t_b, {x, y}), tv, fv);
}
static u32 finite(T *t, u32 x, u32 nmax) {
    return op1(&t->b, OpFOrdGreaterThanEqual, t->t_b, {op1(&t->b, OpFNegate, t->t_f, {ext(&t->b, t->t_f, GLSL_FAbs, {x})}), nmax});
}

static u32 scalar_op(T *t, Alu *a) {
    Builder *b = &t->b;
    u32 f = t->t_f;
    u32 av = 0, bv = 0;
    if (a->sca_src_count == 1) {
        u32 raw = load_operand_raw(t, &a->sca_src[0]);
        av = operand_scalar(t, raw, &a->sca_src[0], 0);
        if (sca_op_operands[a->sca_op] == 2) bv = operand_scalar(t, raw, &a->sca_src[0], 1);
    } else if (a->sca_src_count == 2) {
        av = operand_scalar(t, load_operand_raw(t, &a->sca_src[0]), &a->sca_src[0], 0);
        bv = operand_scalar(t, load_operand_raw(t, &a->sca_src[1]), &a->sca_src[1], 0);
    }
    u32 zf = const_f32(b, 0);
    u32 onef = const_f32(b, 1);
    const float INF = inf_f();
    switch (a->sca_op) {
    case Sca_Adds: return arith(b, OpFAdd, f, av, bv);
    case Sca_Adds_Prev: return arith(b, OpFAdd, f, av, ps_load(t));
    case Sca_Muls: return xmul(t, 1, av, bv);
    case Sca_Muls_Prev: return xmul(t, 1, av, ps_load(t));
    case Sca_Muls_Prev2: {
        // Xenia: -FLT_MAX unless ps != -FLT_MAX, ps and b finite, and b > 0; then a * ps
        u32 pv = ps_load(t);
        u32 nmax = const_f32(b, -FLT_MAX_F);
        u32 c = op1(b, OpLogicalAnd, t->t_b, {op1(b, OpFUnordNotEqual, t->t_b, {pv, nmax}), finite(t, pv, nmax)});
        c = op1(b, OpLogicalAnd, t->t_b,
                {c, op1(b, OpLogicalAnd, t->t_b, {finite(t, bv, nmax), op1(b, OpFOrdGreaterThan, t->t_b, {bv, zf})})});
        u32 x = a->sca_src[0].swizzle[0] == a->sca_src[0].swizzle[1] ? bv : av;
        return select(b, f, c, xmul(t, 1, x, pv), nmax);
    }
    case Sca_Maxs: return sel(t, OpFOrdGreaterThanEqual, av, bv, av, bv);
    case Sca_Mins: return sel(t, OpFOrdLessThan, av, bv, av, bv);
    case Sca_Seqs: return sel(t, OpFOrdEqual, av, zf, onef, zf);
    case Sca_Sgts: return sel(t, OpFOrdGreaterThan, av, zf, onef, zf);
    case Sca_Sges: return sel(t, OpFOrdGreaterThanEqual, av, zf, onef, zf);
    case Sca_Snes: return sel(t, OpFUnordNotEqual, av, zf, onef, zf);
    case Sca_Frcs: return ext(b, f, GLSL_Fract, {av});
    case Sca_Truncs: return ext(b, f, GLSL_Trunc, {av});
    case Sca_Floors: return ext(b, f, GLSL_Floor, {av});
    case Sca_Exp: return ext(b, f, GLSL_Exp2, {av});
    case Sca_Log: return ext(b, f, GLSL_Log2, {av});
    case Sca_Logc: {
        u32 r = ext(b, f, GLSL_Log2, {av});
        u32 ninf = const_f32(b, -INF);
        u32 nmax = const_f32(b, -FLT_MAX_F);
        return sel(t, OpFOrdEqual, r, ninf, nmax, r);
    }
    case Sca_Rcp: return arith(b, OpFDiv, f, onef, av);
    case Sca_Rcpc: case Sca_Rsqc: {
        u32 r = a->sca_op == Sca_Rcpc ? arith(b, OpFDiv, f, onef, av) : ext(b, f, GLSL_InverseSqrt, {av});
        u32 ninf = const_f32(b, -INF);
        u32 nmax = const_f32(b, -FLT_MAX_F);
        r = sel(t, OpFOrdEqual, r, ninf, nmax, r);
        u32 pinf = const_f32(b, INF);
        u32 pmax = const_f32(b, FLT_MAX_F);
        return sel(t, OpFOrdEqual, r, pinf, pmax, r);
    }
    case Sca_Rcpf: case Sca_Rsqf: {
        u32 r = a->sca_op == Sca_Rcpf ? arith(b, OpFDiv, f, onef, av) : ext(b, f, GLSL_InverseSqrt, {av});
        r = sel(t, OpFOrdEqual, r, const_f32(b, INF), zf, r);
        u32 ninf = const_f32(b, -INF);
        u32 nzero = const_f32(b, -0.0f);
        return sel(t, OpFOrdEqual, r, ninf, nzero, r);
    }
    case Sca_Rsq: return ext(b, f, GLSL_InverseSqrt, {av});
    case Sca_Max_As: case Sca_Max_Asf: {
        u32 addr = a->sca_op == Sca_Max_As ? arith(b, OpFAdd, f, av, const_f32(b, 0.5f)) : av;
        store(b, t->v_a0,
              op1(b, OpConvertFToS, t->t_i, {ext(b, f, GLSL_NClamp, {ext(b, f, GLSL_Floor, {addr}), const_f32(b, 0), const_f32(b, 255)})}));
        return sel(t, OpFOrdGreaterThanEqual, av, bv, av, bv);
    }
    case Sca_Subs: return arith(b, OpFSub, f, av, bv);
    case Sca_Subs_Prev: return arith(b, OpFSub, f, av, ps_load(t));
    case Sca_Setp_Eq: case Sca_Setp_Ne: case Sca_Setp_Gt: case Sca_Setp_Ge: {
        static const Op ops[4] = {OpFOrdEqual, OpFUnordNotEqual, OpFOrdGreaterThan, OpFOrdGreaterThanEqual};
        u32 p = op1(b, ops[(int)a->sca_op - (int)Sca_Setp_Eq], t->t_b, {av, zf});
        store(b, t->v_pred, p);
        return select(b, f, p, zf, onef);
    }
    case Sca_Setp_Inv: {
        u32 p = op1(b, OpFOrdEqual, t->t_b, {av, onef});
        store(b, t->v_pred, p);
        return select(b, f, p, zf, sel(t, OpFOrdEqual, av, zf, onef, av));
    }
    case Sca_Setp_Pop: {
        u32 m = arith(b, OpFSub, f, av, onef);
        u32 p = op1(b, OpFOrdLessThanEqual, t->t_b, {m, zf});
        store(b, t->v_pred, p);
        return select(b, f, p, zf, m);
    }
    case Sca_Setp_Clr:
        store(b, t->v_pred, const_bool(b, false));
        return const_f32(b, FLT_MAX_F);
    case Sca_Setp_Rstr: {
        u32 p = op1(b, OpFOrdEqual, t->t_b, {av, zf});
        store(b, t->v_pred, p);
        return select(b, f, p, zf, av);
    }
    case Sca_Kills_Eq: case Sca_Kills_Gt: case Sca_Kills_Ge: case Sca_Kills_Ne: case Sca_Kills_One: {
        static const Op ops[5] = {OpFOrdEqual, OpFOrdGreaterThan, OpFOrdGreaterThanEqual, OpFUnordNotEqual, OpFOrdEqual};
        u32 c = op1(b, ops[(int)a->sca_op - (int)Sca_Kills_Eq], t->t_b, {av, a->sca_op == Sca_Kills_One ? onef : zf});
        demote(t, c);
        return select(b, f, c, onef, zf);
    }
    case Sca_Sqrt: return ext(b, f, GLSL_Sqrt, {av});
    case Sca_Mulsc0: case Sca_Mulsc1: return xmul(t, 1, av, bv);
    case Sca_Addsc0: case Sca_Addsc1: return arith(b, OpFAdd, f, av, bv);
    case Sca_Subsc0: case Sca_Subsc1: return arith(b, OpFSub, f, av, bv);
    case Sca_Sin: return ext(b, f, GLSL_Sin, {av});
    case Sca_Cos: return ext(b, f, GLSL_Cos, {av});
    case Sca_Retain_Prev: return 0;
    case Sca_Op41: case Sca_Op51: case Sca_Op52: case Sca_Op53: case Sca_Op54: case Sca_Op55: case Sca_Op56:
    case Sca_Op57: case Sca_Op58: case Sca_Op59: case Sca_Op60: case Sca_Op61: case Sca_Op62: case Sca_Op63:
        return zf;
    }
    return 0;
}

// fetch destination swizzle: 0-3 component, 4 zero, 5 one, 6 (invalid) zero, 7 keep
void store_fetch_result(T *t, u32 dst, bool rel, u32 dst_swz, u32 value) {
    Builder *b = &t->b;
    u32 mask = 0;
    u32 comps[4];
    for (u32 k = 0; k < 4; k++) {
        u32 s = fetch_dst_component(dst_swz, k);
        if (s <= 3) {
            comps[k] = extract(b, t->t_f, value, s);
            mask |= 1u << k;
        } else if (s == 5) {
            comps[k] = const_f32(b, 1);
            mask |= 1u << k;
        } else if (s == 7) {
            comps[k] = const_f32(b, 0);
        } else {
            comps[k] = const_f32(b, 0);
            mask |= 1u << k;
        }
    }
    if (mask == 0) return;
    u32 v = op1(b, OpCompositeConstruct, t->t_v4, {comps[0], comps[1], comps[2], comps[3]});
    store_masked(t, reg_ptr(t, dst, rel), v, mask);
}

static void emit_cf(T *t, Cf *cf, isize ci) {
    Builder *b = &t->b;
    Program *p = t->p;
    switch (cf->op) {
    case Cf_Exec: case Cf_Exec_End: case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred:
    case Cf_Cond_Exec_Pred_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End: {
        u32 c = condition(t, cf);
        If f = {};
        if (c != 0) f = if_begin(b, c);
        isize first = p->exec_first[ci];
        emit_instrs(t, first, (isize)cf->count);
        if (t->err.n != 0) return;
        // a conditional *_end ends the program only when its condition holds (Xenia ProcessExecInstructionEnd)
        // (structured: nothing executable follows the end, so falling through ends the program)
        if (cf_ends_shader(cf->op) && c != 0 && !t->structured) end_program(t);
        if (c != 0) if_end(b, f);
        if (cf_ends_shader(cf->op) && c == 0 && !t->structured) end_program(t);
        break;
    }
    case Cf_Loop_Start: {
        if (!p->has_labels) {
            t->err = S("loop without labels");
            return;
        }
        u32 lc = loop_constant(t, cf->loop_id);
        u32 count = op1(b, OpBitwiseAnd, t->t_u, {lc, const_u32(b, 0xff)});
        u32 old_lc = load(b, b->t_uvec[4], t->v_lc);
        store(b, t->v_lc, op1(b, OpCompositeConstruct, b->t_uvec[4],
                              {count, extract(b, t->t_u, old_lc, 0), extract(b, t->t_u, old_lc, 1), extract(b, t->t_u, old_lc, 2)}));
        u32 old_al = load(b, b->t_ivec[4], t->v_al);
        u32 start = bitcast(b, t->t_i, op1(b, OpBitFieldUExtract, t->t_u, {lc, const_u32(b, 8), const_u32(b, 8)}));
        if (cf->is_repeat) start = extract(b, t->t_i, old_al, 0);
        store(b, t->v_al, op1(b, OpCompositeConstruct, b->t_ivec[4],
                              {start, extract(b, t->t_i, old_al, 0), extract(b, t->t_i, old_al, 1), extract(b, t->t_i, old_al, 2)}));
        u32 skip = op1(b, OpIEqual, t->t_b, {count, const_u32(b, 0)});
        If f = if_begin(b, skip);
        // skipping the loop pops what was pushed (the loop_end that would pop is jumped over)
        store(b, t->v_lc, old_lc);
        store(b, t->v_al, old_al);
        goto_pc(t, cf->address);
        if_end(b, f);
        break;
    }
    case Cf_Loop_End: {
        if (!p->has_labels) {
            t->err = S("loop without labels");
            return;
        }
        u32 old_lc = load(b, b->t_uvec[4], t->v_lc);
        u32 count = op1(b, OpISub, t->t_u, {extract(b, t->t_u, old_lc, 0), const_u32(b, 1)});
        u32 cont = op1(b, OpINotEqual, t->t_b, {count, const_u32(b, 0)});
        if (cf->pred_break) {
            u32 pv = load(b, t->t_b, t->v_pred);
            u32 brk = cf->condition ? pv : op1(b, OpLogicalNot, t->t_b, {pv});
            cont = op1(b, OpLogicalAnd, t->t_b, {cont, op1(b, OpLogicalNot, t->t_b, {brk})});
        }
        u32 old_al = load(b, b->t_ivec[4], t->v_al);
        If f = if_begin(b, cont);
        store(b, t->v_lc, op1(b, OpCompositeInsert, b->t_uvec[4], {count, old_lc, 0}));
        u32 step = op1(b, OpBitFieldSExtract, t->t_i,
                       {bitcast(b, t->t_i, loop_constant(t, cf->loop_id)), const_u32(b, 16), const_u32(b, 8)});
        store(b, t->v_al, op1(b, OpCompositeInsert, b->t_ivec[4],
                              {op1(b, OpIAdd, t->t_i, {extract(b, t->t_i, old_al, 0), step}), old_al, 0}));
        goto_pc(t, cf->address);
        if_end(b, f);
        // leave: pop
        store(b, t->v_lc, op1(b, OpCompositeConstruct, b->t_uvec[4],
                              {extract(b, t->t_u, old_lc, 1), extract(b, t->t_u, old_lc, 2), extract(b, t->t_u, old_lc, 3), const_u32(b, 0)}));
        store(b, t->v_al, op1(b, OpCompositeConstruct, b->t_ivec[4],
                              {extract(b, t->t_i, old_al, 1), extract(b, t->t_i, old_al, 2), extract(b, t->t_i, old_al, 3), const_i32(b, 0)}));
        break;
    }
    case Cf_Cond_Jmp: {
        u32 c = condition(t, cf);
        if (c == 0) {
            goto_pc(t, cf->address);
        } else {
            If f = if_begin(b, c);
            goto_pc(t, cf->address);
            if_end(b, f);
        }
        break;
    }
    case Cf_Cond_Call: case Cf_Return:
        t->err = S("call / return (not used by Halo 3)");
        break;
    case Cf_Alloc:
        // every alloc commits the pending eM# (Xenia ProcessAllocInstruction); a new `alloc export` also starts with an
        // invalid eA so a stream that is never addressed writes nothing
        if (p->memexport) {
            memexport_flush(t);
            if (cf->alloc_type == 3) store(b, t->v_ea, const_splat(b, 4, 0));
        }
        break;
    case Cf_Nop: case Cf_Mark_Vs_Fetch_Done:
        break;
    }
}

// ---- structure_walk's SPIR-V hooks ----

Sw_Token T::sw_if_not_begin(Cf *cf) {
    If f = if_begin(&b, op1(&b, OpLogicalNot, t_b, {condition(this, cf)}));
    return Sw_Token{{f.merge, f.else_, 0, 0}};
}

void T::sw_if_end(Sw_Token f) { if_end(&b, If{f.v[0], f.v[1]}); }

Sw_Token T::sw_if_not_else_begin(Cf *cf) {
    If_Else f = if_else_begin(&b, op1(&b, OpLogicalNot, t_b, {condition(this, cf)}));
    return Sw_Token{{f.else_, f.merge, 0, 0}};
}

void T::sw_if_else_middle(Sw_Token f) { if_else_middle(&b, If_Else{f.v[0], f.v[1]}); }

void T::sw_if_else_end(Sw_Token f) { if_else_end(&b, If_Else{f.v[0], f.v[1]}); }

// loop_start: as the dispatcher's (push the loop counter and aL), then `if (count == 0) pop else <loop>`.
static void structure_loop_begin(T *t, Cf *cf) {
    Builder *b = &t->b;
    u32 lc = loop_constant(t, cf->loop_id);
    u32 count = op1(b, OpBitwiseAnd, t->t_u, {lc, const_u32(b, 0xff)});
    u32 old_lc = load(b, b->t_uvec[4], t->v_lc);
    store(b, t->v_lc, op1(b, OpCompositeConstruct, b->t_uvec[4],
                          {count, extract(b, t->t_u, old_lc, 0), extract(b, t->t_u, old_lc, 1), extract(b, t->t_u, old_lc, 2)}));
    u32 old_al = load(b, b->t_ivec[4], t->v_al);
    u32 start = bitcast(b, t->t_i, op1(b, OpBitFieldUExtract, t->t_u, {lc, const_u32(b, 8), const_u32(b, 8)}));
    if (cf->is_repeat) start = extract(b, t->t_i, old_al, 0);
    store(b, t->v_al, op1(b, OpCompositeConstruct, b->t_ivec[4],
                          {start, extract(b, t->t_i, old_al, 0), extract(b, t->t_i, old_al, 1), extract(b, t->t_i, old_al, 2)}));
    u32 skip = op1(b, OpIEqual, t->t_b, {count, const_u32(b, 0)});
    t->loop_skip = skip;
    t->loop_old_lc = old_lc;
    t->loop_old_al = old_al;
}

Sw_Token T::sw_loop_begin(Cf *cf) {
    structure_loop_begin(this, cf);
    // the selection around the loop (its skip side pops) and the loop header; the body follows in a block of its own
    If_Else f = if_else_begin(&b, loop_skip);
    store(&b, v_lc, loop_old_lc);
    store(&b, v_al, loop_old_al);
    if_else_middle(&b, f);
    u32 outer = f.merge;
    u32 header = id(&b);
    u32 cont = id(&b);
    u32 merge = id(&b);
    branch(&b, header);
    label(&b, header);
    op0(&b, OpLoopMerge, {merge, cont, 0});
    u32 body = id(&b);
    branch(&b, body);
    label(&b, body);
    return Sw_Token{{header, cont, merge, outer}};
}

// loop_end: the dispatcher's decision (count - 1 != 0, and no predicated break) continues the loop with the counter
// and aL stepped, or leaves it popping both.
void T::sw_loop_end(Cf *cf, Sw_Token tok) {
    T *t = this;
    Builder *b = &t->b;
    u32 header = tok.v[0], cont = tok.v[1], merge = tok.v[2], outer = tok.v[3];
    u32 old_lc = load(b, b->t_uvec[4], t->v_lc);
    u32 count = op1(b, OpISub, t->t_u, {extract(b, t->t_u, old_lc, 0), const_u32(b, 1)});
    u32 again = op1(b, OpINotEqual, t->t_b, {count, const_u32(b, 0)});
    if (cf->pred_break) {
        u32 pv = load(b, t->t_b, t->v_pred);
        u32 brk = cf->condition ? pv : op1(b, OpLogicalNot, t->t_b, {pv});
        again = op1(b, OpLogicalAnd, t->t_b, {again, op1(b, OpLogicalNot, t->t_b, {brk})});
    }
    u32 old_al = load(b, b->t_ivec[4], t->v_al);
    branch_cond(b, again, cont, merge);
    label(b, cont);
    store(b, t->v_lc, op1(b, OpCompositeInsert, b->t_uvec[4], {count, old_lc, 0}));
    u32 step = op1(b, OpBitFieldSExtract, t->t_i,
                   {bitcast(b, t->t_i, loop_constant(t, cf->loop_id)), const_u32(b, 16), const_u32(b, 8)});
    store(b, t->v_al, op1(b, OpCompositeInsert, b->t_ivec[4],
                          {op1(b, OpIAdd, t->t_i, {extract(b, t->t_i, old_al, 0), step}), old_al, 0}));
    branch(b, header);
    label(b, merge);
    u32 lc2 = load(b, b->t_uvec[4], t->v_lc);
    u32 al2 = load(b, b->t_ivec[4], t->v_al);
    store(b, t->v_lc, op1(b, OpCompositeConstruct, b->t_uvec[4],
                          {extract(b, t->t_u, lc2, 1), extract(b, t->t_u, lc2, 2), extract(b, t->t_u, lc2, 3), const_u32(b, 0)}));
    store(b, t->v_al, op1(b, OpCompositeConstruct, b->t_ivec[4],
                          {extract(b, t->t_i, al2, 1), extract(b, t->t_i, al2, 2), extract(b, t->t_i, al2, 3), const_i32(b, 0)}));
    branch(b, outer);
    label(b, outer);
}

void T::sw_emit_cf(Cf *cf, isize ci) { emit_cf(this, cf, ci); }

// ---- the translation ----

static u32 composite_splat(Builder *b, u32 t, u32 v, isize n) {
    Array<u32> parts = {};
    for (isize i = 0; i < n; i++) parts.push(v);
    u32 r = const_composite(b, t, parts);
    parts.free_all();
    return r;
}

Result translate(Container *c, Program *p, u32 abi) {
    Result res = {};
    if (abi != ABI_VERSION && abi != ABI_VERSION_BINDLESS && abi != ABI_VERSION_VIEWS) {
        res.error = S("unsupported Xenos SPIR-V ABI");
        return res;
    }
    T *t = (T *)mem_zalloc(sizeof(T));
    t->c = c;
    t->p = p;
    t->stage = c->stage;
    t->abi6 = abi == ABI_VERSION_BINDLESS;
    t->views = abi == ABI_VERSION_VIEWS;
    t->meta.param_gen = -1;
    t->model = exec_model(c, p);
    if (t->model == Model_Tess_Eval) capability(&t->b, 3);
    t->meta.model = t->model;
    t->meta.labels = p->has_labels;
    t->meta.memexport = p->memexport;
    t->meta.kills = p->kills;
    if (t->abi6) {
        static thread_local u32 rows[256][4];
        memset(rows, 0, sizeof(rows));
        for (const Float_Def &d : c->float_defs) {
            if (d.reg >= 256) {
                res.error = S("float definition outside the stage bank");
                free(t);
                return res;
            }
            memcpy(rows[d.reg], d.value, 16);
            t->meta.overlay.literal_row_mask[d.reg >> 5] |= 1u << (d.reg & 31);
        }
        for (u32 reg = 0; reg < 256; reg++) {
            if (t->meta.overlay.literal_row_mask[reg >> 5] & (1u << (reg & 31))) {
                Float_Def d = {};
                d.reg = reg;
                memcpy(d.value, rows[reg], 16);
                t->meta.defs.push(d);
            }
        }
    } else {
        for (const Float_Def &d : c->float_defs) t->meta.defs.push(d);
    }
    t->meta.float_defs = (int)t->meta.defs.len;
    for (const Vertex_Element &v : c->vertex_elements) t->meta.elements.push(v);
    Builder *b = &t->b;
    builder_init(b);
    t->t_v4 = b->t_vec[4];
    t->t_f = b->t_float;
    t->t_u = b->t_uint;
    t->t_i = b->t_int;
    t->t_b = b->t_bool;
    t->t_pf_v4 = type_ptr(b, SC_Function, t->t_v4);

    capability(b, 1); // Shader
    bool needs_memory = t->abi6 || (c->stage == Stage_Vertex && p->vfetch_count > 0) || p->memexport;
    t->meta.uses_bda = needs_memory && !t->views;
    if (t->views) {
        // Vulkan 1.2: SPIR-V 1.5, guest memory through set 2 (declare_memory_views)
        b->version = SPIRV_VERSION_1_5;
        emit(&b->memory_model, OpMemoryModel, {0, 1}); // Logical, GLSL450
    } else if (needs_memory) {
        capability(b, 5347);                              // PhysicalStorageBufferAddresses
        emit(&b->memory_model, OpMemoryModel, {5348, 1}); // PhysicalStorageBuffer64, GLSL450
        u32 w = type_struct(b, {type_get(b, OpTypeRuntimeArray, {t->t_u})});
        // the runtime array type is shared: decorate once
        decorate(b, type_get(b, OpTypeRuntimeArray, {t->t_u}), Dec_ArrayStride, {4});
        decorate(b, w, Dec_Block);
        member_decorate(b, w, 0, Dec_Offset, {0});
        name(b, w, S("XeWords"));
        t->t_words_ptr = type_ptr(b, SC_PhysicalStorageBuffer, w);
        t->t_word_ptr = type_ptr(b, SC_PhysicalStorageBuffer, t->t_u);
    } else {
        emit(&b->memory_model, OpMemoryModel, {0, 1}); // Logical, GLSL450
    }

    declare_uniforms(t);
    if (t->views && needs_memory) declare_memory_views(t);
    if (t->abi6) {
        declare_push_constants(t);
        declare_bindless(t);
    }
    // literal constants
    for (const Float_Def &d : t->meta.defs) t->defs.set(d.reg, const_vec4_bits(b, d.value));
    // integer literal constants: the k-th defi feeds the k-th distinct loop constant the program uses (loop_literals)
    {
        Array<u32> ids = loop_literal_ids(p);
        for (isize k = 0; k < c->int_defs.len; k++)
            if (k < ids.len) t->int_defs.set(ids[k], const_u32(b, c->int_defs[k].value));
        ids.free_all();
    }

    // registers
    t->n_regs = register_count(c, p);
    t->meta.registers = (int)t->n_regs;

    // main
    u32 fn_type = type_get(b, OpTypeFunction, {b->t_void});
    t->main_fn = id(b);
    name(b, t->main_fn, S("main"));
    u32 entry_label = id(b);

    if (p->temp_rel) {
        u32 at = type_array(b, t->t_v4, t->n_regs);
        t->v_r = local_var(b, at);
        name(b, t->v_r, S("r"));
    } else {
        for (u32 i = 0; i < t->n_regs; i++) {
            u32 v = local_var(b, t->t_v4, const_splat(b, 4, 0));
            name(b, v, tfmt("r%d", i));
            t->v_regs.push(v);
        }
    }
    t->v_ps = local_var(b, t->t_f, const_f32(b, 0));
    t->v_pred = local_var(b, t->t_b, const_bool(b, false));
    t->v_a0 = local_var(b, t->t_i, const_i32(b, 0));
    {
        u32 z = const_composite(b, b->t_ivec[4], {const_i32(b, 0), const_i32(b, 0), const_i32(b, 0), const_i32(b, 0)});
        t->v_al = local_var(b, b->t_ivec[4], z);
    }
    t->v_lc = local_var(b, b->t_uvec[4], const_usplat(b, 4, 0));
    t->v_lod = local_var(b, t->t_f, const_f32(b, 0));
    u32 zero3 = const_splat(b, 3, 0);
    t->v_grad_h = local_var(b, b->t_vec[3], zero3);
    t->v_grad_v = local_var(b, b->t_vec[3], zero3);
    name(b, t->v_ps, S("ps"));
    name(b, t->v_pred, S("p0"));
    name(b, t->v_a0, S("a0"));
    name(b, t->v_al, S("aL"));
    u32 zero4 = const_splat(b, 4, 0);
    switch (t->model) {
    case Model_Vertex: case Model_Tess_Eval: {
        u32 at = type_array(b, t->t_v4, 16);
        u32 init = composite_splat(b, type_array(b, t->t_v4, 16), zero4, 16);
        t->v_o = local_var(b, at, init);
        t->v_opos = local_var(b, t->t_v4, zero4);
        t->v_opts = local_var(b, t->t_v4, zero4);
        break;
    }
    case Model_Fragment: {
        u32 at = type_array(b, t->t_v4, 4);
        u32 init = const_composite(b, type_array(b, t->t_v4, 4), {zero4, zero4, zero4, zero4});
        t->v_oc = local_var(b, at, init);
        t->v_odepth = local_var(b, t->t_v4, zero4);
        break;
    }
    case Model_Compute:
        break;
    }
    if (p->memexport) {
        t->v_ea = local_var(b, t->t_v4, zero4);
        u32 at = type_array(b, t->t_v4, 5);
        u32 init = const_composite(b, type_array(b, t->t_v4, 5), {zero4, zero4, zero4, zero4, zero4});
        t->v_em = local_var(b, at, init);
        t->v_em_mask = local_var(b, t->t_u, const_u32(b, 0));
    }
    // labels: nested selections and loops when the program has their shapes (structure_walk), else the dispatcher
    t->structured = p->has_labels && structure_walk(t, 0, p->cf.len, false);
    bool dispatch = p->has_labels && !t->structured;
    if (dispatch) t->v_pc = local_var(b, t->t_i, const_i32(b, 0));

    op0(b, OpFunction, {b->t_void, t->main_fn, 0, fn_type});
    label(b, entry_label);
    // fn_vars are spliced after this label at assembly time
    isize body_start = b->body.len;

    // zero the registers, then the stage inputs
    if (p->temp_rel) store(b, t->v_r, composite_splat(b, type_array(b, t->t_v4, t->n_regs), zero4, t->n_regs));
    stage_inputs(t);

    // control flow
    t->l_end = id(b);
    if (dispatch) {
        t->l_header = id(b);
        t->l_continue = id(b);
        t->l_merge = id(b);
        t->l_sw_merge = id(b);
        for (isize ci = 0; ci < p->labels.len; ci++)
            if (p->labels[ci]) t->case_labels.set(ci, id(b));
        if (!t->case_labels.find(0)) t->case_labels.set(0, id(b));
        branch(b, t->l_header);
        label(b, t->l_header);
        op0(b, OpLoopMerge, {t->l_merge, t->l_continue, 0});
        u32 body = id(b);
        branch(b, body);
        label(b, body);
        u32 pc = load(b, t->t_i, t->v_pc);
        op0(b, OpSelectionMerge, {t->l_sw_merge, 0});
        // OpSwitch selector default (literal label)*
        Array<u32> sw = {};
        sw.push(pc);
        sw.push(t->l_sw_merge);
        Array<isize> keys = {};
        t->case_labels.each([&](const isize &k, const u32 &) { keys.push(k); });
        tool_sort(keys);
        for (isize k : keys) {
            sw.push((u32)k);
            sw.push(t->case_labels.get(k));
        }
        op0(b, OpSwitch, sw);
        sw.free_all();
        keys.free_all();
        b->block_open = false;
        label(b, t->case_labels.get(0));
    }
    if (t->structured) {
        if (!structure_walk(t, 0, p->cf.len, true) && t->err.n == 0)
            t->err = S("internal: the structured control flow did not translate");
    } else {
        for (isize ci = 0; ci < p->cf.len; ci++) {
            if (ci > 0 && dispatch && p->labels[ci]) {
                // fall into the next case through the loop: pc = ci
                if (b->block_open) {
                    store(b, t->v_pc, const_i32(b, (i32)ci));
                    branch(b, t->l_continue);
                }
                label(b, t->case_labels.get(ci));
            }
            if (!b->block_open) label(b, id(b)); // unreachable code after an exec_end / jump
            emit_cf(t, &p->cf[ci], ci);
            if (t->err.n != 0) break;
        }
    }
    if (dispatch) {
        // the program ran off the end of the control flow: end
        branch(b, t->l_sw_merge);
        label(b, t->l_sw_merge);
        branch(b, t->l_merge);
        label(b, t->l_continue);
        branch(b, t->l_header);
        label(b, t->l_merge);
        branch(b, t->l_end);
    } else {
        branch(b, t->l_end);
    }
    label(b, t->l_end);
    if (p->memexport) memexport_flush(t);
    stage_outputs(t);
    op0(b, OpReturn);
    b->block_open = false;
    op0(b, OpFunctionEnd);
    if (t->err.n != 0) {
        res.error = t->err;
        builder_destroy(b);
        free(t);
        return res;
    }
    if (t->abi6) assign_bindless_offsets(t);
    // splice the function variables after the entry label
    {
        Array<u32> tail = {};
        tail.append(b->body.data + body_start, b->body.len - body_start);
        b->body.resize(body_start);
        b->body.append(b->fn_vars);
        b->body.append(tail);
        tail.free_all();
    }
    // entry point and execution modes
    {
        Array<u32> ep = {};
        ep.push((u32)t->model);
        ep.push(t->main_fn);
        Array<u32> ep_name = str_words(S("main"));
        ep.append(ep_name);
        ep.append(t->interface);
        emitv(&b->entry_points, OpEntryPoint, Ids(), ep);
        ep_name.free_all();
        ep.free_all();
        switch (t->model) {
        case Model_Fragment:
            emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 7}); // OriginUpperLeft
            if (t->meta.depth_output) emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 12}); // DepthReplacing
            break;
        case Model_Compute:
            emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 17, 64, 1, 1}); // LocalSize
            break;
        case Model_Tess_Eval:
            emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 22}); // Triangles
            emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 2});  // SpacingFractionalEven (Xenia: continuous / adaptive)
            emit(&b->exec_modes, OpExecutionMode, {t->main_fn, 4});  // VertexOrderCw
            break;
        case Model_Vertex:
            break;
        }
    }
    res.words = builder_finish(b);
    res.meta = t->meta;
    builder_destroy(b);
    t->defs.free_all();
    t->int_defs.free_all();
    t->tex.free_all();
    t->smp.free_all();
    t->case_labels.free_all();
    t->interface.free_all();
    t->v_regs.free_all();
    free(t);
    return res;
}

// The host stage a guest shader becomes (both backends).
Exec_Model exec_model(Container *c, Program *p) {
    Exec_Model model = c->stage == Stage_Pixel ? Model_Fragment : Model_Vertex;
    // a vertex shader that only writes memory (particles, contrails, beams, light volumes, ripples, water
    // tessellation factors) becomes a compute shader: one invocation per guest vertex
    if (c->stage == Stage_Vertex && p->memexport && (p->exports & 0xffff) == 0) model = Model_Compute;
    // a vertex shader reading r1 before writing it runs behind the Xenos tessellator (Halo 3 water): r0.xyz =
    // barycentrics (zyx), r1.x = patch index (Xenia kTriangleDomainPatchIndexed) -> tessellation evaluation shader
    if (c->stage == Stage_Vertex && model == Model_Vertex && (p->unfed_reads & 2) != 0) model = Model_Tess_Eval;
    return model;
}

// The loop constants the program uses, in first-use order: the k-th integer literal constant (defi) feeds the k-th
// (key layout unresolved; every retail use has one defi and one loop constant). Both backends.
Array<u32> loop_literal_ids(Program *p) {
    Array<u32> ids = {};
    for (const Cf &cf : p->cf) {
        if (cf.op != Cf_Loop_Start && cf.op != Cf_Loop_End) continue;
        if (!array_contains(ids, cf.loop_id)) ids.push(cf.loop_id);
    }
    return ids;
}

// The register file a translation declares (both backends): every register the program names, a pixel shader's
// interpolators and the param gen register after them, the whole file when aL-relative addressing indexes it.
u32 register_count(Container *c, Program *p) {
    u32 n = (u32)tmax(p->max_temp + 1, 1);
    if (c->stage == Stage_Pixel) {
        n = tmax(n, (u32)c->interpolators.len + 1);
        for (const Interpolator &v : c->interpolators) n = tmax(n, v.reg + 1);
    }
    if (p->temp_rel) n = 64;
    return n;
}

// One-call entry: the D3D shader object (+ container virtual part) and the physical microcode as stored in a tag.
Result translate_shader(Slice<u8> object, Slice<u8> physical, Stage stage, u32 abi, Guest_Grid guest_grid) {
    Container c;
    if (container_parse(object, physical, stage, &c) != Parse_None) {
        Result r = {};
        r.error = S("container");
        return r;
    }
    Program p;
    bool ok = program_build(&c, &p);
    Result r = {};
    if (!ok) {
        r.error = p.error;
    } else {
        p.guest_grid = guest_grid;
        r = translate(&c, &p, abi);
    }
    program_destroy(&p);
    container_destroy(&c);
    return r;
}

// Whether a product of these operands needs the Xenos zero rule: not when both are the same value (x * x is 0 only
// for x = 0, and inf * inf = inf either way), nor when one is a literal constant whose used components are finite
// and non-zero (then IEEE and Xenos agree but for the sign of a zero result). Shared by both backends.
static bool zero_rule_lit(Slice<Float_Def> defs, const Operand *o) {
    if (o->is_temp || o->rel != 0) return false;
    for (const Float_Def &d : defs) {
        if (d.reg != o->reg) continue;
        for (int k = 0; k < 4; k++) {
            u32 bits = d.value[o->swizzle[k]] & 0x7fffffff;
            if (bits == 0 || bits >= 0x7f800000) return false;
        }
        return true;
    }
    return false;
}

bool zero_rule(Slice<Float_Def> defs, const Operand *x, const Operand *y) {
    if (operand_eq(*x, *y)) return false;
    return !zero_rule_lit(defs, x) && !zero_rule_lit(defs, y);
}

} // namespace xenos
