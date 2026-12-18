// Xenos microcode -> HLSL (Shader Model 6.0, for DXC -> DXIL / Direct3D 12): the second backend of this package. It
// shares everything above the code generator with the SPIR-V backend (translate.cpp): the container (container.cpp),
// the decoded program and its facts (program.cpp, ucode.cpp), the host stage (exec_model), the register file
// (register_count), the literal constants (loop_literal_ids), the product zero rule (zero_rule), the sampler variants
// (sampler_variant), the VPOS sample position (param_gen_centred) and the structured control flow (structure_walk,
// through the sw_* hooks below). It emits the same operations in the same order as the SPIR-V backend, statement for
// instruction, with the same IEEE choices (ordered comparisons but `!=`, NaN-ignoring min / max / clamp, the Xenos
// zero rule on products), and fills the same Meta, which the pack builder compares field by field with the SPIR-V
// translation's (shaderpack --dxil). DXC compiles the text with -Gis (IEEE strictness: no fast-math, the HLSL
// counterpart of the SPIR-V NoContraction / no fast-math modules) and HLSL 2021.
//
// The binding ABI is xenos.h's, register = binding and space = set (D3D12 section there); the Vulkan buffer device
// addresses become raw buffer views (vertex streams t0-t15 space2, memexport ranges u0-u3 space2). Control flow:
//   straight-line programs: `do { ... } while (false)` (an exec_end before the last cf breaks out of it);
//   structured programs (structure_walk): nested `if` / `[loop] while (true)` as the SPIR-V selections and loops;
//   any other program: the dispatcher, `[loop] while (true) { switch (xe_pc) { case ci: { ... } } break; }` where a
//   jump is `xe_pc = target; continue;` and the end of the program a `break;` (out of the switch, then the loop).
//
// Every helper that emits a temporary writes a line, so a call with more than one such argument is split into locals
// in source order (C++ leaves the order of argument evaluation open).
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "hlsl.h"

namespace xenos {

// ---- text ----

// a new temporary of type ty holding expr
Str hl_tmp(H *h, const char *ty, Str expr) {
    Str n = tfmt("t%d", h->tmp);
    h->tmp += 1;
    hl_line(h, "%s %s = %s;", ty, n, expr);
    return n;
}

// a float literal with exactly the bits of v (as the SPIR-V backend's const_f32)
Str hl_flit(float v) {
    u32 bits;
    memcpy(&bits, &v, 4);
    if (bits == 0) return S("0.0");
    // integers below 2^24 in decimal (the range test first: converting a larger float to an integer is undefined)
    if (bits != 0x80000000u && v > -16777216.0f && v < 16777216.0f) {
        i64 i = (i64)v;
        if ((float)i == v) return tfmt("%d.0", i);
    }
    return tfmt("asfloat(0x%08Xu)", bits);
}

Str hl_ulit(u32 v) { return tfmt("%du", v); }

static const char *hl_vtype(int n) {
    switch (n) {
    case 1: return "float";
    case 2: return "float2";
    case 3: return "float3";
    }
    return "float4";
}

Str hl_splat(int n, float v) {
    if (n == 1) return hl_flit(v);
    return tfmt("((%s)%s)", hl_vtype(n), hl_flit(v));
}

Str hl_comp(Str v, u32 k) { return tfmt("%s.%s", v, XYZW_STR[k & 3]); }

Str hl_profile(Exec_Model m) {
    switch (m) {
    case Model_Vertex: return S("vs_6_0");
    case Model_Tess_Eval: return S("ds_6_0");
    case Model_Fragment: return S("ps_6_0");
    case Model_Compute: return S("cs_6_0");
    }
    return S("");
}

static void hlsl_emit_cf(H *h, Cf *cf, isize ci);

// ---- entry ----

HLSL_Result translate_hlsl(Container *c, Program *p) {
    HLSL_Result res = {};
    H *h = (H *)mem_zalloc(sizeof(H));
    h->c = c;
    h->p = p;
    h->stage = c->stage;
    h->meta.param_gen = -1;
    h->model = exec_model(c, p);
    h->meta.model = h->model;
    h->meta.labels = p->has_labels;
    h->meta.memexport = p->memexport;
    h->meta.kills = p->kills;
    h->meta.float_defs = (int)c->float_defs.len;
    for (const Float_Def &d : c->float_defs) h->meta.defs.push(d);
    for (const Vertex_Element &v : c->vertex_elements) h->meta.elements.push(v);
    h->meta.uses_bda = (c->stage == Stage_Vertex && p->vfetch_count > 0) || p->memexport;
    {
        Array<u32> ids = loop_literal_ids(p);
        for (isize k = 0; k < c->int_defs.len; k++)
            if (k < ids.len) h->int_defs.set(ids[k], c->int_defs[k].value);
        ids.free_all();
    }
    h->n_regs = register_count(c, p);
    h->reg_array = p->temp_rel;
    h->meta.registers = (int)h->n_regs;
    h->structured = p->has_labels && structure_walk(h, 0, p->cf.len, false);
    h->dispatch = p->has_labels && !h->structured;

    h->indent = 1;
    // state
    if (h->reg_array) {
        hl_line(h, "float4 r[%d] = (float4[%d])0;", h->n_regs, h->n_regs);
    } else {
        for (u32 i = 0; i < h->n_regs; i++) hl_line(h, "float4 r%d = 0.0;", i);
    }
    hl_line(h, "float xe_ps = 0.0;");
    hl_line(h, "bool xe_p0 = false;");
    hl_line(h, "int xe_a0 = 0;");
    hl_line(h, "int4 xe_aL = 0;");
    hl_line(h, "uint4 xe_lc = 0u;");
    hl_line(h, "float xe_lod = 0.0;");
    hl_line(h, "float3 xe_grad_h = 0.0;");
    hl_line(h, "float3 xe_grad_v = 0.0;");
    switch (h->model) {
    case Model_Vertex: case Model_Tess_Eval:
        for (int i = 0; i < 16; i++) hl_line(h, "float4 o%d = 0.0;", i);
        hl_line(h, "float4 oPos = 0.0;");
        hl_line(h, "float4 oPts = 0.0;");
        break;
    case Model_Fragment:
        for (int i = 0; i < 4; i++) hl_line(h, "float4 oC%d = 0.0;", i);
        hl_line(h, "float4 oDepth = 0.0;");
        break;
    case Model_Compute:
        break;
    }
    if (p->memexport) {
        hl_line(h, "float4 eA = 0.0;");
        for (int i = 0; i < 5; i++) hl_line(h, "float4 eM%d = 0.0;", i);
        hl_line(h, "uint xe_em_mask = 0u;");
    }
    if (h->dispatch) hl_line(h, "int xe_pc = 0;");

    hl_stage_inputs(h);

    // control flow
    if (h->dispatch) {
        hl_open(h, "[loop] while (true) {");
        hl_open(h, "switch (xe_pc) {");
        hl_open(h, "case 0: {");
        h->open = true;
    } else if (!h->structured) {
        hl_open(h, "do {");
    }
    if (h->structured) {
        if (!structure_walk(h, 0, p->cf.len, true) && h->err.n == 0)
            h->err = S("internal: the structured control flow did not translate");
    } else {
        for (isize ci = 0; ci < p->cf.len; ci++) {
            if (ci > 0 && h->dispatch && p->labels[ci]) {
                // fall into the next case through the loop: pc = ci
                if (h->open) {
                    hl_line(h, "xe_pc = %d;", ci);
                    hl_line(h, "continue;");
                }
                hl_close(h);
                hl_open(h, "case %d: {", ci);
            }
            h->open = true; // (unreachable code after an exec_end / jump runs nowhere)
            hlsl_emit_cf(h, &p->cf[ci], ci);
            if (h->err.n != 0) break;
        }
    }
    if (h->dispatch) {
        // the program ran off the end of the control flow: end
        hl_line(h, "break;");
        hl_close(h);
        hl_line(h, "default:");
        hl_line(h, "\tbreak;");
        hl_close(h);
        hl_line(h, "break;");
        hl_close(h);
    } else if (!h->structured) {
        hl_close(h, "} while (false);");
    }
    if (p->memexport) hl_memexport_flush(h);
    hl_stage_outputs(h);
    if (h->err.n != 0) {
        res.error = h->err;
        Meta &m = h->meta;
        m.textures.free_all();
        m.memexport_streams.free_all();
        m.defs.free_all();
        m.elements.free_all();
    } else {
        res.meta = h->meta;
        res.profile = hl_profile(h->model);
        res.text = hl_assemble(h);
    }
    h->decls.b.free_all();
    h->fns.b.free_all();
    h->body.b.free_all();
    h->int_defs.free_all();
    h->tex.free_all();
    h->smp.free_all();
    free(h);
    return res;
}

// One-call entry, as translate_shader.
HLSL_Result translate_shader_hlsl(Slice<u8> object, Slice<u8> physical, Stage stage, Guest_Grid guest_grid) {
    Container c;
    if (container_parse(object, physical, stage, &c) != Parse_None) {
        HLSL_Result r = {};
        r.error = S("container");
        return r;
    }
    Program p;
    bool ok = program_build(&c, &p);
    HLSL_Result r = {};
    if (!ok) {
        r.error = p.error;
    } else {
        p.guest_grid = guest_grid;
        r = translate_hlsl(&c, &p);
    }
    program_destroy(&p);
    container_destroy(&c);
    return r;
}

// ---- operands ----

// the register's lvalue
Str hl_reg(H *h, u32 reg, bool rel) {
    if (!h->reg_array) return tfmt("r%d", tmin(reg, h->n_regs - 1));
    if (rel) {
        Str i = hl_tmp(h, "int", tfmt("clamp(%d + xe_aL.x, 0, %d)", reg, h->n_regs - 1));
        return tfmt("r[%s]", i);
    }
    return tfmt("r[%d]", reg >= h->n_regs ? h->n_regs - 1 : reg);
}

static Str hl_swizzle_str(const u8 swz[4]) {
    return tfmt("%s%s%s%s", XYZW_STR[swz[0]], XYZW_STR[swz[1]], XYZW_STR[swz[2]], XYZW_STR[swz[3]]);
}

// the operand's register / constant, unswizzled (a temporary, or an expression free of side effects)
Str hl_operand_raw(H *h, const Operand *o) {
    if (o->is_temp) return hl_tmp(h, "float4", hl_reg(h, o->reg, o->rel != 0));
    if (o->rel == 0) {
        // the last def of the register wins, as the SPIR-V backend's map
        Str lit = {};
        for (const Float_Def &d : h->c->float_defs) {
            if (d.reg != o->reg) continue;
            lit = tfmt("asfloat(uint4(0x%08Xu, 0x%08Xu, 0x%08Xu, 0x%08Xu))", d.value[0], d.value[1], d.value[2], d.value[3]);
        }
        if (lit.n != 0) return hl_tmp(h, "float4", lit);
        return tfmt("xe_c[%d]", o->reg);
    }
    const char *base = o->rel == 2 ? "xe_a0" : "xe_aL.x";
    Str i = hl_tmp(h, "int", tfmt("%s + %d", base, (i32)o->reg));
    return hl_tmp(h, "float4", tfmt("xe_c[clamp(%s, 0, 255)]", i));
}

static Str hl_modifiers(Str v, const Operand *o) {
    Str r = v;
    if (o->abs) r = tfmt("abs(%s)", r);
    if (o->negate) r = tfmt("-(%s)", r);
    return r;
}

static Str hl_operand(H *h, const Operand *o) {
    Str raw = hl_operand_raw(h, o);
    Str v = raw;
    if (!swizzle_is_identity(o->swizzle)) v = tfmt("%s.%s", raw, hl_swizzle_str(o->swizzle));
    if (str_eq(v, raw) && !o->abs && !o->negate && str_has_prefix(raw, "t")) return raw;
    return hl_tmp(h, "float4", hl_modifiers(v, o));
}

// scalar component k of the operand's swizzle (scalar ops: k 0 = `a`, 1 = `b`)
static Str hl_operand_scalar(H *h, Str raw, const Operand *o, int k) {
    return hl_tmp(h, "float", hl_modifiers(hl_comp(raw, (u32)o->swizzle[k]), o));
}

// Xenos multiplication: 0 * anything (including inf / NaN) = 0. The SPIR-V backend's test NMin(|a|, |x|) == 0 is
// written `a == 0 || x == 0`, the same for every input (NMin returns the non-NaN operand; both NaN: false either
// way) without depending on how a target treats NaN in min (DXIL FMin is minNum, DXC's SPIR-V FMin is undefined).
static Str hl_xmul(H *h, int n, Str a, Str x, bool exact = true) {
    const char *ty = hl_vtype(n);
    Str prod = hl_tmp(h, ty, tfmt("%s * %s", a, x));
    if (!exact) return prod;
    if (n == 1) return hl_tmp(h, ty, tfmt("((%s == 0.0) || (%s == 0.0)) ? 0.0 : %s", a, x, prod));
    Str z = hl_tmp(h, str_cstr(tfmt("bool%d", n)), tfmt("or(%s == 0.0, %s == 0.0)", a, x));
    return hl_tmp(h, ty, tfmt("select(%s, %s, %s)", z, hl_splat(n, 0), prod));
}

static Str hl_cmp_select(H *h, int n, const char *op, Str x, Str y, Str if_true, Str if_false) {
    if (n == 1) return hl_tmp(h, "float", tfmt("(%s %s %s) ? %s : %s", x, op, y, if_true, if_false));
    return hl_tmp(h, hl_vtype(n), tfmt("select(%s %s %s, %s, %s)", x, op, y, if_true, if_false));
}

static void hl_demote(H *h, Str cond) {
    if (h->model != Model_Fragment) return;
    hl_open(h, "if (%s) {", cond);
    if (h->p->memexport) hl_memexport_flush(h);
    hl_line(h, "discard;");
    hl_close(h);
}

// ---- control flow ----

static Str hl_bool_constant(u32 index) {
    u32 dw = index >> 5;
    return tfmt("((xe_b[%d].%s & 0x%08Xu) != 0u)", dw >> 2, XYZW_STR[dw & 3], (u32)1 << (index & 31));
}

static Str hl_loop_constant(H *h, u32 id) {
    if (u32 *v = h->int_defs.find(id)) return hl_ulit(*v);
    return tfmt("xe_i[%d].%s", id >> 2, XYZW_STR[id & 3]);
}

// the cf's condition as a bool expression, "" when unconditional
static Str hl_condition(H *h, Cf *cf) {
    (void)h;
    switch (cf->op) {
    case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End: {
        Str c = hl_bool_constant(cf->bool_index);
        return cf->condition ? c : tfmt("!%s", c);
    }
    case Cf_Cond_Exec_Pred: case Cf_Cond_Exec_Pred_End:
        return S(cf->condition ? "xe_p0" : "!xe_p0");
    case Cf_Cond_Jmp: case Cf_Cond_Call: {
        if (cf->unconditional) return S("");
        if (cf->predicated) return S(cf->condition ? "xe_p0" : "!xe_p0");
        Str c = hl_bool_constant(cf->bool_index);
        return cf->condition ? c : tfmt("!%s", c);
    }
    default:
        return S("");
    }
}

static void hl_goto_pc(H *h, u32 target) {
    hl_line(h, "xe_pc = %d;", target);
    hl_line(h, "continue;");
    h->open = false;
}

// the end of the program: out of the dispatcher's switch (then its loop), or out of the straight-line do / while
static void hl_end_program(H *h) {
    hl_line(h, "break;");
    h->open = false;
}

struct HL_Loop_Push {
    Str count; // the new count (uint)
    Str old;   // the loop counter stack before the push
};

// loop_start: push the loop counter (count) and aL (start, or aL itself for a repeat loop)
static HL_Loop_Push hl_loop_push(H *h, Cf *cf, Str *old_al) {
    Str lc = hl_tmp(h, "uint", hl_loop_constant(h, cf->loop_id));
    Str count = hl_tmp(h, "uint", tfmt("%s & 0xFFu", lc));
    Str old_lc = hl_tmp(h, "uint4", "xe_lc");
    hl_line(h, "xe_lc = uint4(%s, %s.xyz);", count, old_lc);
    *old_al = hl_tmp(h, "int4", "xe_aL");
    Str start = cf->is_repeat ? tfmt("%s.x", *old_al) : tfmt("int((%s >> 8u) & 0xFFu)", lc);
    hl_line(h, "xe_aL = int4(%s, %s.xyz);", start, *old_al);
    return HL_Loop_Push{count, old_lc};
}

// loop_end's decision: count - 1 != 0 and no predicated break continues the loop
static void hl_loop_end_test(H *h, Cf *cf, Str *old_lc, Str *count, Str *cont, Str *old_al) {
    *old_lc = hl_tmp(h, "uint4", "xe_lc");
    *count = hl_tmp(h, "uint", tfmt("%s.x - 1u", *old_lc));
    Str again = tfmt("%s != 0u", *count);
    if (cf->pred_break) {
        const char *brk = cf->condition ? "xe_p0" : "!xe_p0";
        again = tfmt("(%s) && !(%s)", again, brk);
    }
    *cont = hl_tmp(h, "bool", again);
    *old_al = hl_tmp(h, "int4", "xe_aL");
}

// the loop continues: the counter and aL stepped
static void hl_loop_step(H *h, Cf *cf, Str old_lc, Str count, Str old_al) {
    hl_line(h, "xe_lc = uint4(%s, %s.yzw);", count, old_lc);
    Str lcv = hl_tmp(h, "uint", hl_loop_constant(h, cf->loop_id));
    Str step = hl_tmp(h, "int", tfmt("int(%s << 8u) >> 24", lcv)); // bits 16-23, signed
    hl_line(h, "xe_aL = int4(%s.x + %s, %s.yzw);", old_al, step, old_al);
}

static void hl_emit_instrs(H *h, isize first, int count);

static void hlsl_emit_cf(H *h, Cf *cf, isize ci) {
    Program *p = h->p;
    switch (cf->op) {
    case Cf_Exec: case Cf_Exec_End: case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred:
    case Cf_Cond_Exec_Pred_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End: {
        Str c = hl_condition(h, cf);
        if (c.n != 0) hl_open(h, "if (%s) {", c);
        hl_emit_instrs(h, p->exec_first[ci], (int)cf->count);
        if (h->err.n != 0) return;
        // a conditional *_end ends the program only when its condition holds (Xenia ProcessExecInstructionEnd)
        // (structured: nothing executable follows the end, so falling through ends the program)
        if (cf_ends_shader(cf->op) && c.n != 0 && !h->structured) hl_end_program(h);
        if (c.n != 0) {
            hl_close(h);
            h->open = true;
        }
        if (cf_ends_shader(cf->op) && c.n == 0 && !h->structured) hl_end_program(h);
        break;
    }
    case Cf_Loop_Start: {
        if (!p->has_labels) {
            h->err = S("loop without labels");
            return;
        }
        Str old_al;
        HL_Loop_Push old_lc = hl_loop_push(h, cf, &old_al);
        hl_open(h, "if (%s == 0u) {", old_lc.count);
        // skipping the loop pops what was pushed (the loop_end that would pop is jumped over)
        hl_line(h, "xe_lc = %s;", old_lc.old);
        hl_line(h, "xe_aL = %s;", old_al);
        hl_goto_pc(h, cf->address);
        hl_close(h);
        h->open = true;
        break;
    }
    case Cf_Loop_End: {
        if (!p->has_labels) {
            h->err = S("loop without labels");
            return;
        }
        Str old_lc, count, cont, old_al;
        hl_loop_end_test(h, cf, &old_lc, &count, &cont, &old_al);
        hl_open(h, "if (%s) {", cont);
        hl_loop_step(h, cf, old_lc, count, old_al);
        hl_goto_pc(h, cf->address);
        hl_close(h);
        h->open = true;
        // leave: pop
        hl_line(h, "xe_lc = uint4(%s.yzw, 0u);", old_lc);
        hl_line(h, "xe_aL = int4(%s.yzw, 0);", old_al);
        break;
    }
    case Cf_Cond_Jmp: {
        Str c = hl_condition(h, cf);
        if (c.n == 0) {
            hl_goto_pc(h, cf->address);
        } else {
            hl_open(h, "if (%s) {", c);
            hl_goto_pc(h, cf->address);
            hl_close(h);
            h->open = true;
        }
        break;
    }
    case Cf_Cond_Call: case Cf_Return:
        h->err = S("call / return (not used by Halo 3)");
        break;
    case Cf_Alloc:
        // every alloc commits the pending eM# (Xenia ProcessAllocInstruction); a new `alloc export` also starts with an
        // invalid eA so a stream that is never addressed writes nothing
        if (p->memexport) {
            hl_memexport_flush(h);
            if (cf->alloc_type == 3) hl_line(h, "eA = 0.0;");
        }
        break;
    case Cf_Nop: case Cf_Mark_Vs_Fetch_Done:
        break;
    }
}

// ---- the structured control flow hooks (structure_walk) ----

Sw_Token H::sw_if_not_begin(Cf *cf) {
    hl_open(this, "if (!(%s)) {", hl_condition(this, cf));
    return {};
}

void H::sw_if_end(Sw_Token) { hl_close(this); }

Sw_Token H::sw_if_not_else_begin(Cf *cf) {
    hl_open(this, "if (!(%s)) {", hl_condition(this, cf));
    return {};
}

void H::sw_if_else_middle(Sw_Token) {
    indent -= 1;
    hl_line(this, "} else {");
    indent += 1;
}

void H::sw_if_else_end(Sw_Token) { hl_close(this); }

// loop_start: as the dispatcher's push, then `if (count == 0) pop else <loop>`
Sw_Token H::sw_loop_begin(Cf *cf) {
    Str old_al;
    HL_Loop_Push push = hl_loop_push(this, cf, &old_al);
    hl_open(this, "if (%s == 0u) {", push.count);
    hl_line(this, "xe_lc = %s;", push.old);
    hl_line(this, "xe_aL = %s;", old_al);
    indent -= 1;
    hl_line(this, "} else {");
    indent += 1;
    hl_open(this, "[loop] while (true) {");
    return {};
}

// loop_end: the dispatcher's decision continues the loop with the counter and aL stepped, or leaves it popping both
void H::sw_loop_end(Cf *cf, Sw_Token) {
    Str old_lc, count, cont, old_al;
    hl_loop_end_test(this, cf, &old_lc, &count, &cont, &old_al);
    hl_line(this, "if (!%s) break;", cont);
    hl_loop_step(this, cf, old_lc, count, old_al);
    hl_close(this);
    Str lc2 = hl_tmp(this, "uint4", "xe_lc");
    Str al2 = hl_tmp(this, "int4", "xe_aL");
    hl_line(this, "xe_lc = uint4(%s.yzw, 0u);", lc2);
    hl_line(this, "xe_aL = int4(%s.yzw, 0);", al2);
    hl_close(this);
}

void H::sw_emit_cf(Cf *cf, isize ci) { hlsl_emit_cf(this, cf, ci); }

// ---- instructions ----

static void hl_emit_alu(H *h, Alu *a);

static void hl_emit_instr_body(H *h, Instr *in) {
    switch (in->kind) {
    case Instr_Alu: hl_emit_alu(h, &in->alu); break;
    case Instr_Vfetch: hl_emit_vfetch(h, in); break;
    case Instr_Tfetch: hl_emit_tfetch(h, in); break;
    }
}

// The instructions of an exec in order; a run predicated on the same p0 value shares one `if` (as emit_instrs).
static void hl_emit_instrs(H *h, isize first, int count) {
    int k = 0;
    while (k < count) {
        Instr *in = &h->p->instrs[first + k];
        bool condition;
        bool predicated = instr_predicate(in, &condition);
        if (!predicated) {
            hl_emit_instr_body(h, in);
            k += 1;
        } else {
            hl_open(h, "if (%sxe_p0) {", condition ? "" : "!");
            while (k < count) {
                Instr *run = &h->p->instrs[first + k];
                bool c2;
                bool p2 = instr_predicate(run, &c2);
                if (!p2 || c2 != condition) break;
                hl_emit_instr_body(h, run);
                k += 1;
                if (instr_writes_predicate(run) || h->err.n != 0) break;
            }
            hl_close(h);
        }
        if (h->err.n != 0) return;
    }
}

static Str hl_mask_str(u32 mask) {
    char m[5];
    int n = 0;
    for (u32 k = 0; k < 4; k++)
        if (mask & (1u << k)) m[n++] = XYZW_STR[k][0];
    return str_temp_clone(str_of(m, n));
}

// write `value` (a float4) into the components of `mask` of the lvalue
void hl_store_masked(H *h, Str lv, Str value, u32 mask) {
    if (mask == 0) return;
    if (mask == 0xf) {
        hl_line(h, "%s = %s;", lv, value);
        return;
    }
    Str m = hl_mask_str(mask);
    hl_line(h, "%s.%s = %s.%s;", lv, m, value, m);
}

// write the scalar `value` into the components of `mask` (a splat)
static void hl_store_splat(H *h, Str lv, Str value, u32 mask) {
    if (mask == 0) return;
    if (mask == 0xf) {
        hl_line(h, "%s = %s;", lv, value);
        return;
    }
    hl_line(h, "%s.%s = %s;", lv, hl_mask_str(mask), value);
}

static Str hl_vector_op(H *h, Alu *a, const Str s[3]);
static Str hl_scalar_op(H *h, Alu *a);
static Str hl_export_lvalue(H *h, u32 reg);

static void hl_emit_alu(H *h, Alu *a) {
    // all sources are read before any result is written (co-issue)
    int nv = (int)vec_op_operands[a->vec_op];
    u32 vm = alu_vec_result_mask(a);
    u32 sm = alu_sca_result_mask(a);
    u32 c0 = alu_const0_mask(a);
    u32 c1 = alu_const1_mask(a);
    bool vec_state = a->vec_op == Vec_Max_A || (a->vec_op >= Vec_Setp_Eq_Push && a->vec_op <= Vec_Setp_Ge_Push) ||
                     (a->vec_op >= Vec_Kill_Eq && a->vec_op <= Vec_Kill_Ne);
    Str vres = {};
    if (vm != 0 || vec_state) {
        Str src[3] = {};
        for (int i = 0; i < nv; i++) src[i] = hl_operand(h, &a->vec_src[i]);
        vres = hl_vector_op(h, a, src);
        if (vres.n != 0 && a->vec_clamp) vres = hl_tmp(h, "float4", tfmt("saturate(%s)", vres));
    }
    Str sres = {}; // scalar result (float)
    if (a->sca_op != Sca_Retain_Prev) {
        sres = hl_scalar_op(h, a);
        if (sres.n != 0) {
            hl_line(h, "xe_ps = %s;", sres); // the previous scalar is the unclamped result (Xenia)
            if (a->sca_clamp) sres = hl_tmp(h, "float", tfmt("saturate(%s)", sres));
        }
    } else if (sm != 0) {
        sres = hl_tmp(h, "float", "xe_ps");
        if (a->sca_clamp) sres = hl_tmp(h, "float", tfmt("saturate(%s)", sres));
    }
    if (h->err.n != 0) return;
    if (a->is_export) {
        // the float constant holding a memexport stream constant (as emit_alu)
        if (a->vec_dest == EXPORT_ADDRESS && h->p->memexport) {
            for (int i = nv - 1; i >= 0; i--) {
                Operand *o = &a->vec_src[i];
                if (o->is_temp || o->rel != 0) continue;
                if (!array_contains(h->meta.memexport_streams, o->reg)) h->meta.memexport_streams.push(o->reg);
                break;
            }
        }
        Str lv = hl_export_lvalue(h, a->vec_dest);
        if (lv.n == 0) return;
        if (vres.n != 0) hl_store_masked(h, lv, vres, vm);
        if (sres.n != 0 && sm != 0) hl_store_splat(h, lv, sres, sm);
        if (c0 != 0) hl_store_splat(h, lv, S("0.0"), c0);
        if (c1 != 0) hl_store_splat(h, lv, S("1.0"), c1);
        if (a->vec_dest >= EXPORT_DATA0 && a->vec_dest <= EXPORT_DATA0 + 4 && h->p->memexport)
            hl_line(h, "xe_em_mask = xe_em_mask | %s;", hl_ulit(1u << (a->vec_dest - EXPORT_DATA0)));
        return;
    }
    if (vres.n != 0 && vm != 0) hl_store_masked(h, hl_reg(h, a->vec_dest, a->vec_dest_rel), vres, vm);
    if (sres.n != 0 && sm != 0) hl_store_splat(h, hl_reg(h, a->sca_dest, a->sca_dest_rel), sres, sm);
}

// the export register's variable ("" for none), recording the outputs in the meta as export_ptr does
static Str hl_export_lvalue(H *h, u32 reg) {
    if (reg == EXPORT_ADDRESS) return S(h->p->memexport ? "eA" : "");
    if (reg >= EXPORT_DATA0 && reg <= EXPORT_DATA0 + 4) return h->p->memexport ? tfmt("eM%d", reg - EXPORT_DATA0) : S("");
    switch (h->model) {
    case Model_Vertex: case Model_Tess_Eval:
        if (reg < 16) return tfmt("o%d", reg);
        if (reg == EXPORT_VS_POSITION) return S("oPos");
        if (reg == EXPORT_VS_POINT_SIZE) {
            h->meta.point_size = true;
            return S("oPts");
        }
        break;
    case Model_Fragment:
        if (reg < 4) {
            h->meta.color_outputs |= 1u << reg;
            return tfmt("oC%d", reg);
        }
        if (reg == EXPORT_PS_DEPTH) {
            h->meta.depth_output = true;
            return S("oDepth");
        }
        break;
    case Model_Compute:
        break;
    }
    return S("");
}

static Str hl_sel(H *h, Str c, Str x, Str y) { return hl_tmp(h, "float", tfmt("%s ? %s : %s", c, x, y)); }

static Str hl_vector_op(H *h, Alu *a, const Str s[3]) {
    Str one4 = hl_splat(4, 1);
    Str zero4 = hl_splat(4, 0);
    Slice<Float_Def> defs = h->c->float_defs.slice();
    switch (a->vec_op) {
    case Vec_Add: return hl_tmp(h, "float4", tfmt("%s + %s", s[0], s[1]));
    case Vec_Mul: return hl_xmul(h, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1]));
    case Vec_Mad: {
        Str m = hl_xmul(h, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1]));
        return hl_tmp(h, "float4", tfmt("%s + %s", m, s[2]));
    }
    case Vec_Max: return hl_cmp_select(h, 4, ">=", s[0], s[1], s[0], s[1]);
    case Vec_Min: return hl_cmp_select(h, 4, "<", s[0], s[1], s[0], s[1]);
    case Vec_Seq: return hl_cmp_select(h, 4, "==", s[0], s[1], one4, zero4);
    case Vec_Sgt: return hl_cmp_select(h, 4, ">", s[0], s[1], one4, zero4);
    case Vec_Sge: return hl_cmp_select(h, 4, ">=", s[0], s[1], one4, zero4);
    case Vec_Sne: return hl_cmp_select(h, 4, "!=", s[0], s[1], one4, zero4);
    case Vec_Frc: return hl_tmp(h, "float4", tfmt("frac(%s)", s[0]));
    case Vec_Trunc: return hl_tmp(h, "float4", tfmt("trunc(%s)", s[0]));
    case Vec_Floor: return hl_tmp(h, "float4", tfmt("floor(%s)", s[0]));
    case Vec_Cnd_Eq: return hl_cmp_select(h, 4, "==", s[0], zero4, s[1], s[2]);
    case Vec_Cnd_Ge: return hl_cmp_select(h, 4, ">=", s[0], zero4, s[1], s[2]);
    case Vec_Cnd_Gt: return hl_cmp_select(h, 4, ">", s[0], zero4, s[1], s[2]);
    case Vec_Dp4: case Vec_Dp3: case Vec_Dp2_Add: {
        int n = a->vec_op == Vec_Dp4 ? 4 : (a->vec_op == Vec_Dp3 ? 3 : 2);
        Str prod = hl_xmul(h, 4, s[0], s[1], zero_rule(defs, &a->vec_src[0], &a->vec_src[1]));
        Str sum = hl_tmp(h, "float", hl_comp(prod, 0));
        for (int k = 1; k < n; k++) sum = hl_tmp(h, "float", tfmt("%s + %s", sum, hl_comp(prod, (u32)k)));
        if (a->vec_op == Vec_Dp2_Add) sum = hl_tmp(h, "float", tfmt("%s + %s", sum, hl_comp(s[2], 0)));
        return hl_tmp(h, "float4", tfmt("(float4)%s", sum));
    }
    case Vec_Cube: {
        // operand 0: x = src.z, y = src.w, z = src.x (Xenia ProcessVectorAluOperation kCube)
        Str x = hl_tmp(h, "float", hl_comp(s[0], 2));
        Str y = hl_tmp(h, "float", hl_comp(s[0], 3));
        Str z = hl_tmp(h, "float", hl_comp(s[0], 0));
        Str ax = hl_tmp(h, "float", tfmt("abs(%s)", x));
        Str ay = hl_tmp(h, "float", tfmt("abs(%s)", y));
        Str az = hl_tmp(h, "float", tfmt("abs(%s)", z));
        Str nx = hl_tmp(h, "float", tfmt("-%s", x));
        Str ny = hl_tmp(h, "float", tfmt("-%s", y));
        Str nz = hl_tmp(h, "float", tfmt("-%s", z));
        Str is_z = hl_tmp(h, "bool", tfmt("(%s >= %s) && (%s >= %s)", az, ax, az, ay));
        Str is_y = hl_tmp(h, "bool", tfmt("%s >= %s", ay, ax));
        Str zneg = hl_tmp(h, "bool", tfmt("%s < 0.0", z));
        Str yneg = hl_tmp(h, "bool", tfmt("%s < 0.0", y));
        Str xneg = hl_tmp(h, "bool", tfmt("%s < 0.0", x));
        // z major: (-y, z<0 ? -x : x, z, z<0 ? 5 : 4)
        Str zr[4] = {ny, hl_sel(h, zneg, nx, x), z, hl_sel(h, zneg, S("5.0"), S("4.0"))};
        // y major: (y<0 ? -z : z, x, y, y<0 ? 3 : 2)
        Str yr[4] = {hl_sel(h, yneg, nz, z), x, y, hl_sel(h, yneg, S("3.0"), S("2.0"))};
        // x major: (-y, x<0 ? z : -z, x, x<0 ? 1 : 0)
        Str xr[4] = {ny, hl_sel(h, xneg, z, nz), x, hl_sel(h, xneg, S("1.0"), S("0.0"))};
        Str r[4];
        for (int k = 0; k < 4; k++) r[k] = hl_sel(h, is_z, zr[k], hl_sel(h, is_y, yr[k], xr[k]));
        r[2] = hl_tmp(h, "float", tfmt("%s * 2.0", r[2]));
        return hl_tmp(h, "float4", tfmt("float4(%s, %s, %s, %s)", r[0], r[1], r[2], r[3]));
    }
    case Vec_Max4: {
        Str m = hl_tmp(h, "float", hl_comp(s[0], 0));
        for (u32 k = 1; k < 4; k++) m = hl_tmp(h, "float", tfmt("max(%s, %s)", m, hl_comp(s[0], k)));
        return hl_tmp(h, "float4", tfmt("(float4)%s", m));
    }
    case Vec_Setp_Eq_Push: case Vec_Setp_Ne_Push: case Vec_Setp_Gt_Push: case Vec_Setp_Ge_Push: {
        static const char *const ops[4] = {"==", "!=", ">", ">="};
        const char *op = ops[(int)a->vec_op - (int)Vec_Setp_Eq_Push];
        hl_line(h, "xe_p0 = (%s == 0.0) && (%s %s 0.0);", hl_comp(s[0], 3), hl_comp(s[1], 3), op);
        Str c = hl_tmp(h, "bool", tfmt("(%s == 0.0) && (%s %s 0.0)", hl_comp(s[0], 0), hl_comp(s[1], 0), op));
        Str v = hl_tmp(h, "float", tfmt("(%s ? -1.0 : %s) + 1.0", c, hl_comp(s[0], 0)));
        return hl_tmp(h, "float4", tfmt("(float4)%s", v));
    }
    case Vec_Kill_Eq: case Vec_Kill_Gt: case Vec_Kill_Ge: case Vec_Kill_Ne: {
        static const char *const ops[4] = {"==", ">", ">=", "!="};
        Str c = hl_tmp(h, "bool", tfmt("any(%s %s %s)", s[0], ops[(int)a->vec_op - (int)Vec_Kill_Eq], s[1]));
        hl_demote(h, c);
        return hl_tmp(h, "float4", tfmt("(float4)(%s ? 1.0 : 0.0)", c));
    }
    case Vec_Dst: {
        Str y = hl_xmul(h, 1, hl_comp(s[0], 1), hl_comp(s[1], 1));
        return hl_tmp(h, "float4", tfmt("float4(1.0, %s, %s, %s)", y, hl_comp(s[0], 2), hl_comp(s[1], 3)));
    }
    case Vec_Max_A: {
        Str fl = hl_tmp(h, "float", tfmt("floor(%s + 0.5)", hl_comp(s[0], 3)));
        hl_line(h, "xe_a0 = int(clamp(%s, -256.0, 255.0));", fl);
        return hl_cmp_select(h, 4, ">=", s[0], s[1], s[0], s[1]);
    }
    case Vec_Op30: case Vec_Op31:
        return S("");
    }
    return S("");
}

template <typename... A> static Str hl_f(H *h, const char *e, const A &...a) { return hl_tmp(h, "float", tfmt(e, a...)); }
static Str hl_ps(H *h) { return hl_tmp(h, "float", "xe_ps"); }

static Str hl_scalar_op(H *h, Alu *a) {
    Str av = {}, bv = {};
    if (a->sca_src_count == 1) {
        Str raw = hl_operand_raw(h, &a->sca_src[0]);
        av = hl_operand_scalar(h, raw, &a->sca_src[0], 0);
        if (sca_op_operands[a->sca_op] == 2) bv = hl_operand_scalar(h, raw, &a->sca_src[0], 1);
    } else if (a->sca_src_count == 2) {
        av = hl_operand_scalar(h, hl_operand_raw(h, &a->sca_src[0]), &a->sca_src[0], 0);
        bv = hl_operand_scalar(h, hl_operand_raw(h, &a->sca_src[1]), &a->sca_src[1], 0);
    }
    const float FLT_MAX_F = 3.4028234663852886e38f;
    float INF;
    {
        u32 bits = 0x7f800000u;
        memcpy(&INF, &bits, 4);
    }
    switch (a->sca_op) {
    case Sca_Adds: return hl_f(h, "%s + %s", av, bv);
    case Sca_Adds_Prev: return hl_f(h, "%s + %s", av, hl_ps(h));
    case Sca_Muls: return hl_xmul(h, 1, av, bv);
    case Sca_Muls_Prev: return hl_xmul(h, 1, av, hl_ps(h));
    case Sca_Muls_Prev2: {
        // Xenia: -FLT_MAX unless ps != -FLT_MAX, ps and b finite, and b > 0; then a * ps
        Str pv = hl_ps(h);
        Str nmax = hl_flit(-FLT_MAX_F);
        Str c = hl_tmp(h, "bool", tfmt("(%s != %s) && (-abs(%s) >= %s)", pv, nmax, pv, nmax));
        c = hl_tmp(h, "bool", tfmt("%s && ((-abs(%s) >= %s) && (%s > 0.0))", c, bv, nmax, bv));
        Str x = a->sca_src[0].swizzle[0] == a->sca_src[0].swizzle[1] ? bv : av;
        Str m = hl_xmul(h, 1, x, pv);
        return hl_f(h, "%s ? %s : %s", c, m, nmax);
    }
    case Sca_Maxs: return hl_f(h, "(%s >= %s) ? %s : %s", av, bv, av, bv);
    case Sca_Mins: return hl_f(h, "(%s < %s) ? %s : %s", av, bv, av, bv);
    case Sca_Seqs: return hl_f(h, "(%s == 0.0) ? 1.0 : 0.0", av);
    case Sca_Sgts: return hl_f(h, "(%s > 0.0) ? 1.0 : 0.0", av);
    case Sca_Sges: return hl_f(h, "(%s >= 0.0) ? 1.0 : 0.0", av);
    case Sca_Snes: return hl_f(h, "(%s != 0.0) ? 1.0 : 0.0", av);
    case Sca_Frcs: return hl_f(h, "frac(%s)", av);
    case Sca_Truncs: return hl_f(h, "trunc(%s)", av);
    case Sca_Floors: return hl_f(h, "floor(%s)", av);
    case Sca_Exp: return hl_f(h, "exp2(%s)", av);
    case Sca_Log: return hl_f(h, "log2(%s)", av);
    case Sca_Logc: {
        Str r = hl_f(h, "log2(%s)", av);
        return hl_f(h, "(%s == %s) ? %s : %s", r, hl_flit(-INF), hl_flit(-FLT_MAX_F), r);
    }
    case Sca_Rcp: return hl_f(h, "1.0 / %s", av);
    case Sca_Rcpc: case Sca_Rsqc: {
        Str r = a->sca_op == Sca_Rcpc ? hl_f(h, "1.0 / %s", av) : hl_f(h, "rsqrt(%s)", av);
        r = hl_f(h, "(%s == %s) ? %s : %s", r, hl_flit(-INF), hl_flit(-FLT_MAX_F), r);
        return hl_f(h, "(%s == %s) ? %s : %s", r, hl_flit(INF), hl_flit(FLT_MAX_F), r);
    }
    case Sca_Rcpf: case Sca_Rsqf: {
        Str r = a->sca_op == Sca_Rcpf ? hl_f(h, "1.0 / %s", av) : hl_f(h, "rsqrt(%s)", av);
        r = hl_f(h, "(%s == %s) ? 0.0 : %s", r, hl_flit(INF), r);
        return hl_f(h, "(%s == %s) ? %s : %s", r, hl_flit(-INF), hl_flit(-0.0f), r);
    }
    case Sca_Rsq: return hl_f(h, "rsqrt(%s)", av);
    case Sca_Max_As: case Sca_Max_Asf: {
        Str addr = a->sca_op == Sca_Max_As ? hl_f(h, "%s + 0.5", av) : av;
        hl_line(h, "xe_a0 = int(clamp(floor(%s), 0.0, 255.0));", addr);
        return hl_f(h, "(%s >= %s) ? %s : %s", av, bv, av, bv);
    }
    case Sca_Subs: return hl_f(h, "%s - %s", av, bv);
    case Sca_Subs_Prev: return hl_f(h, "%s - %s", av, hl_ps(h));
    case Sca_Setp_Eq: case Sca_Setp_Ne: case Sca_Setp_Gt: case Sca_Setp_Ge: {
        static const char *const ops[4] = {"==", "!=", ">", ">="};
        Str pr = hl_tmp(h, "bool", tfmt("%s %s 0.0", av, ops[(int)a->sca_op - (int)Sca_Setp_Eq]));
        hl_line(h, "xe_p0 = %s;", pr);
        return hl_f(h, "%s ? 0.0 : 1.0", pr);
    }
    case Sca_Setp_Inv: {
        Str pr = hl_tmp(h, "bool", tfmt("%s == 1.0", av));
        hl_line(h, "xe_p0 = %s;", pr);
        Str inner = hl_f(h, "(%s == 0.0) ? 1.0 : %s", av, av);
        return hl_f(h, "%s ? 0.0 : %s", pr, inner);
    }
    case Sca_Setp_Pop: {
        Str m = hl_f(h, "%s - 1.0", av);
        Str pr = hl_tmp(h, "bool", tfmt("%s <= 0.0", m));
        hl_line(h, "xe_p0 = %s;", pr);
        return hl_f(h, "%s ? 0.0 : %s", pr, m);
    }
    case Sca_Setp_Clr:
        hl_line(h, "xe_p0 = false;");
        return hl_flit(FLT_MAX_F);
    case Sca_Setp_Rstr: {
        Str pr = hl_tmp(h, "bool", tfmt("%s == 0.0", av));
        hl_line(h, "xe_p0 = %s;", pr);
        return hl_f(h, "%s ? 0.0 : %s", pr, av);
    }
    case Sca_Kills_Eq: case Sca_Kills_Gt: case Sca_Kills_Ge: case Sca_Kills_Ne: case Sca_Kills_One: {
        static const char *const ops[5] = {"==", ">", ">=", "!=", "=="};
        Str c = hl_tmp(h, "bool", tfmt("%s %s %s", av, ops[(int)a->sca_op - (int)Sca_Kills_Eq],
                                       a->sca_op == Sca_Kills_One ? "1.0" : "0.0"));
        hl_demote(h, c);
        return hl_f(h, "%s ? 1.0 : 0.0", c);
    }
    case Sca_Sqrt: return hl_f(h, "sqrt(%s)", av);
    case Sca_Mulsc0: case Sca_Mulsc1: return hl_xmul(h, 1, av, bv);
    case Sca_Addsc0: case Sca_Addsc1: return hl_f(h, "%s + %s", av, bv);
    case Sca_Subsc0: case Sca_Subsc1: return hl_f(h, "%s - %s", av, bv);
    case Sca_Sin: return hl_f(h, "sin(%s)", av);
    case Sca_Cos: return hl_f(h, "cos(%s)", av);
    case Sca_Retain_Prev: return S("");
    case Sca_Op41: case Sca_Op51: case Sca_Op52: case Sca_Op53: case Sca_Op54: case Sca_Op55: case Sca_Op56:
    case Sca_Op57: case Sca_Op58: case Sca_Op59: case Sca_Op60: case Sca_Op61: case Sca_Op62: case Sca_Op63:
        return S("0.0");
    }
    return S("");
}

// fetch destination swizzle: 0-3 component, 4 zero, 5 one, 6 (invalid) zero, 7 keep (as store_fetch_result)
void hl_store_fetch_result(H *h, u32 dst, bool rel, u32 dst_swz, Str value) {
    u32 mask = 0;
    Str comps[4];
    for (u32 k = 0; k < 4; k++) {
        u32 s = fetch_dst_component(dst_swz, k);
        if (s <= 3) {
            comps[k] = hl_comp(value, s);
            mask |= 1u << k;
        } else if (s == 5) {
            comps[k] = S("1.0");
            mask |= 1u << k;
        } else if (s == 7) {
            comps[k] = S("0.0");
        } else {
            comps[k] = S("0.0");
            mask |= 1u << k;
        }
    }
    if (mask == 0) return;
    Str v = hl_tmp(h, "float4", tfmt("float4(%s, %s, %s, %s)", comps[0], comps[1], comps[2], comps[3]));
    hl_store_masked(h, hl_reg(h, dst, rel), v, mask);
}

} // namespace xenos
