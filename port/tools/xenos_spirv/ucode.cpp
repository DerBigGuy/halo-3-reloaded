// Xenos (Xbox 360 GPU) shader microcode decoding. Bit layouts follow Xenia's src/xenia/gpu/ucode.h (3-Clause BSD,
// has207/xenia-edge 15f7f1a): every instruction is 32-bit dwords in host order after a byte swap of the guest
// (big-endian) words, bitfields allocated from the least significant bit.
//
// Control flow: pairs of 48-bit instructions packed in 3 dwords. ALU / fetch: 96-bit (3 dwords), addressed in
// units of 3 dwords from the start of the microcode.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "xenos.h"

namespace xenos {

const char *const cf_op_names[16] = {"nop", "exec", "exece", "cexec", "cexece", "pexec", "pexece", "loop", "endloop", "ccall", "ret", "cjmp", "alloc", "cexec_pc", "cexece_pc", "vfetch_done"};

bool cf_is_exec(Cf_Op op) {
    switch (op) {
    case Cf_Exec: case Cf_Exec_End: case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred:
    case Cf_Cond_Exec_Pred_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End:
        return true;
    default:
        return false;
    }
}

bool cf_ends_shader(Cf_Op op) {
    switch (op) {
    case Cf_Exec_End: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred_End: case Cf_Cond_Exec_Pred_Clean_End:
        return true;
    default:
        return false;
    }
}

static inline u32 bits(u32 v, u32 lo, u32 n) { return (v >> lo) & ((1u << n) - 1); }
static inline i32 sbits(u32 v, u32 lo, u32 n) { return (i32)(v << (32 - lo - n)) >> (32 - n); }

Cf cf_decode(u32 w0, u32 w1) {
    Cf cf = {};
    cf.w0 = w0;
    cf.w1 = w1;
    cf.op = (Cf_Op)bits(w1, 12, 4);
    cf.addr_mode = bits(w1, 11, 1);
    switch (cf.op) {
    case Cf_Exec: case Cf_Exec_End: case Cf_Cond_Exec: case Cf_Cond_Exec_End: case Cf_Cond_Exec_Pred:
    case Cf_Cond_Exec_Pred_End: case Cf_Cond_Exec_Pred_Clean: case Cf_Cond_Exec_Pred_Clean_End:
        cf.address = bits(w0, 0, 12);
        cf.count = bits(w0, 12, 3);
        cf.is_yield = bits(w0, 15, 1) != 0;
        cf.sequence = bits(w0, 16, 12);
        switch (cf.op) {
        case Cf_Exec: case Cf_Exec_End:
            cf.pred_clean = bits(w1, 9, 1) != 0;
            break;
        case Cf_Cond_Exec_Pred: case Cf_Cond_Exec_Pred_End:
            cf.pred_clean = bits(w1, 9, 1) != 0;
            cf.condition = bits(w1, 10, 1) != 0;
            break;
        default:
            cf.bool_index = bits(w1, 2, 8);
            cf.condition = bits(w1, 10, 1) != 0;
            break;
        }
        break;
    case Cf_Loop_Start:
        cf.address = bits(w0, 0, 13);
        cf.is_repeat = bits(w0, 13, 1) != 0;
        cf.loop_id = bits(w0, 16, 5);
        break;
    case Cf_Loop_End:
        cf.address = bits(w0, 0, 13);
        cf.loop_id = bits(w0, 16, 5);
        cf.pred_break = bits(w0, 21, 1) != 0;
        cf.condition = bits(w1, 10, 1) != 0;
        break;
    case Cf_Cond_Call: case Cf_Cond_Jmp:
        cf.address = bits(w0, 0, 13);
        cf.unconditional = bits(w0, 13, 1) != 0;
        cf.predicated = bits(w0, 14, 1) != 0;
        cf.bool_index = bits(w1, 2, 8);
        cf.condition = bits(w1, 10, 1) != 0;
        break;
    case Cf_Alloc:
        cf.alloc_size = bits(w0, 0, 3);
        cf.alloc_type = bits(w1, 9, 2);
        break;
    case Cf_Nop: case Cf_Return: case Cf_Mark_Vs_Fetch_Done:
        break;
    }
    return cf;
}

// the control flow program: every pair before the ALU / fetch area, which starts at the lowest exec address (code
// after an exec_end is still reachable by jumps; Xenia Shader::AnalyzeUcode bounds it the same way)
Array<Cf> cf_program(const Array<u32> &ucode) {
    Array<Cf> out = {};
    isize limit = ucode.len / 3; // in 3-dword units
    for (isize i = 0; i + 3 <= ucode.len && i / 3 < limit; i += 3) {
        u32 d0 = ucode[i], d1 = ucode[i + 1], d2 = ucode[i + 2];
        Cf a = cf_decode(d0, d1 & 0xffff);
        Cf b = cf_decode((d1 >> 16) | (d2 << 16), d2 >> 16);
        out.push(a);
        out.push(b);
        if (cf_is_exec(a.op) && a.count > 0) limit = tmin(limit, (isize)a.address);
        if (cf_is_exec(b.op) && b.count > 0) limit = tmin(limit, (isize)b.address);
    }
    return out;
}

// ---- ALU ----

const char *const vec_op_names[32] = {"add", "mul", "max", "min", "seq", "sgt", "sge", "sne", "frc", "trunc", "floor", "mad", "cndeq", "cndge", "cndgt", "dp4", "dp3", "dp2add", "cube", "max4", "setp_eq_push", "setp_ne_push", "setp_gt_push", "setp_ge_push", "kill_eq", "kill_gt", "kill_ge", "kill_ne", "dst", "maxa", "op30", "op31"};
const u8 vec_op_operands[32] = {2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 3, 3, 3, 3, 2, 2, 3, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 0, 0};
const char *const sca_op_names[64] = {"adds", "adds_prev", "muls", "muls_prev", "muls_prev2", "maxs", "mins", "seqs", "sgts", "sges", "snes", "frcs", "truncs", "floors", "exp", "logc", "log", "rcpc", "rcpf", "rcp", "rsqc", "rsqf", "rsq", "maxas", "maxasf", "subs", "subs_prev", "setp_eq", "setp_ne", "setp_gt", "setp_ge", "setp_inv", "setp_pop", "setp_clr", "setp_rstr", "kills_eq", "kills_gt", "kills_ge", "kills_ne", "kills_one", "sqrt", "op41", "mulsc", "mulsc", "addsc", "addsc", "subsc", "subsc", "sin", "cos", "retain_prev", "op51", "op52", "op53", "op54", "op55", "op56", "op57", "op58", "op59", "op60", "op61", "op62", "op63"};
const u8 sca_op_operands[64] = {2, 1, 2, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 3, 3, 3, 3, 3, 3, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

// relative swizzle -> absolute component
static inline u8 alu_swz(u32 swizzle, u32 i) { return (u8)(((swizzle >> (2 * i)) + i) & 3); }

static Operand alu_operand(const u32 w[3], u32 i) {
    // i: 1..3
    Operand op = {};
    u32 reg = 0;
    switch (i) {
    case 1: reg = bits(w[2], 16, 8); break;
    case 2: reg = bits(w[2], 8, 8); break;
    case 3: reg = bits(w[2], 0, 8); break;
    }
    u32 sel = 0;
    switch (i) {
    case 1: sel = bits(w[2], 31, 1); break;
    case 2: sel = bits(w[2], 30, 1); break;
    case 3: sel = bits(w[2], 29, 1); break;
    }
    u32 swz = 0, neg = 0;
    switch (i) {
    case 1: swz = bits(w[1], 16, 8); neg = bits(w[1], 26, 1); break;
    case 2: swz = bits(w[1], 8, 8); neg = bits(w[1], 25, 1); break;
    case 3: swz = bits(w[1], 0, 8); neg = bits(w[1], 24, 1); break;
    }
    op.negate = neg != 0;
    op.is_temp = sel != 0;
    bool const_0_rel = bits(w[1], 31, 1) != 0;
    bool const_1_rel = bits(w[1], 30, 1) != 0;
    bool a0_rel = bits(w[1], 29, 1) != 0;
    if (op.is_temp) {
        op.reg = reg & 0x3f;
        op.rel = (reg & 0x40) != 0 ? 1 : 0;
        op.abs = (reg & 0x80) != 0;
    } else {
        op.reg = reg;
        bool src1_temp = bits(w[2], 31, 1) != 0;
        bool src2_temp = bits(w[2], 30, 1) != 0;
        bool addressed = false;
        switch (i) {
        case 1: addressed = const_0_rel; break;
        case 2: addressed = src1_temp ? const_0_rel : const_1_rel; break;
        case 3: addressed = (src1_temp && src2_temp) ? const_0_rel : const_1_rel; break;
        }
        if (addressed) op.rel = a0_rel ? 2 : 1;
        op.abs = bits(w[0], 7, 1) != 0;
    }
    for (u32 k = 0; k < 4; k++) op.swizzle[k] = alu_swz(swz, k);
    return op;
}

Alu alu_decode(const u32 w[3]) {
    Alu a = {};
    memcpy(a.w, w, sizeof a.w);
    a.vec_dest = bits(w[0], 0, 6);
    a.vec_dest_rel = bits(w[0], 6, 1) != 0;
    a.abs_constants = bits(w[0], 7, 1) != 0;
    a.sca_dest = bits(w[0], 8, 6);
    a.sca_dest_rel = bits(w[0], 14, 1) != 0;
    a.is_export = bits(w[0], 15, 1) != 0;
    a.vec_mask = bits(w[0], 16, 4);
    a.sca_mask = bits(w[0], 20, 4);
    a.vec_clamp = bits(w[0], 24, 1) != 0;
    a.sca_clamp = bits(w[0], 25, 1) != 0;
    a.sca_op = (Sca_Op)bits(w[0], 26, 6);
    a.pred_condition = bits(w[1], 27, 1) != 0;
    a.predicated = bits(w[1], 28, 1) != 0;
    a.const_a0_rel = bits(w[1], 29, 1) != 0;
    a.vec_op = (Vec_Op)bits(w[2], 24, 5);
    int nv = (int)vec_op_operands[a.vec_op];
    for (int i = 0; i < nv; i++) a.vec_src[i] = alu_operand(w, (u32)(i + 1));
    switch (sca_op_operands[a.sca_op]) {
    case 1: case 2: {
        a.sca_src_count = 1;
        a.sca_src[0] = alu_operand(w, 3);
        // the scalar `b` component: Z when the vector operation reads source 3, else X (Xenia ParseAluInstruction)
        u32 src3_swz = bits(w[1], 0, 8);
        a.sca_src[0].swizzle[0] = alu_swz(src3_swz, 3);
        a.sca_src[0].swizzle[1] = alu_swz(src3_swz, nv == 3 ? 2 : 0);
        break;
    }
    case 3: {
        // mulsc / addsc / subsc: constant c#.w (a) and temporary r#.x (b)
        a.sca_src_count = 2;
        u32 src3_swz = bits(w[1], 0, 8);
        bool neg = bits(w[1], 24, 1) != 0;
        Operand c = {};
        c.is_temp = false;
        c.reg = bits(w[2], 0, 8);
        c.rel = 0;
        c.abs = a.abs_constants;
        c.negate = neg;
        bool src1_temp = bits(w[2], 31, 1) != 0;
        bool src2_temp = bits(w[2], 30, 1) != 0;
        bool const_0_rel = bits(w[1], 31, 1) != 0;
        bool const_1_rel = bits(w[1], 30, 1) != 0;
        bool addressed = (src1_temp && src2_temp) ? const_0_rel : const_1_rel;
        if (addressed) c.rel = a.const_a0_rel ? 2 : 1;
        c.swizzle[0] = alu_swz(src3_swz, 3);
        Operand t = {};
        t.is_temp = true;
        t.abs = a.abs_constants;
        t.negate = neg;
        t.reg = ((u32)a.sca_op & 1) | (bits(w[2], 29, 1) << 1) | (src3_swz & 0x3c);
        t.swizzle[0] = alu_swz(src3_swz, 0);
        a.sca_src[0] = c;
        a.sca_src[1] = t;
        break;
    }
    }
    return a;
}

// write masks of the vector and scalar results, and of the constant 0 / 1 export components (ucode.h)
u32 alu_vec_result_mask(const Alu *a) {
    u32 m = a->vec_mask;
    if (a->is_export) m &= ~a->sca_mask;
    return m;
}
u32 alu_sca_result_mask(const Alu *a) {
    u32 m = a->sca_mask;
    if (a->is_export) m &= ~a->vec_mask;
    return m;
}
u32 alu_const0_mask(const Alu *a) {
    if (!a->is_export || !a->sca_dest_rel) return 0;
    return 0xf & ~(a->vec_mask | a->sca_mask);
}
u32 alu_const1_mask(const Alu *a) {
    if (!a->is_export) return 0;
    return a->vec_mask & a->sca_mask;
}

// ---- fetch ----

Fetch_Op fetch_op(const u32 w[3]) { return (Fetch_Op)bits(w[0], 0, 5); }

Vertex_Fetch vfetch_decode(const u32 w[3]) {
    Vertex_Fetch f = {};
    f.src_reg = bits(w[0], 5, 6);
    f.src_rel = bits(w[0], 11, 1) != 0;
    f.dst_reg = bits(w[0], 12, 6);
    f.dst_rel = bits(w[0], 18, 1) != 0;
    f.const_index = bits(w[0], 20, 5) * 3 + bits(w[0], 25, 2);
    f.prefetch_count = bits(w[0], 27, 3);
    f.src_swz = bits(w[0], 30, 2);
    f.dst_swz = bits(w[1], 0, 12);
    f.is_signed = bits(w[1], 12, 1) != 0;
    f.is_normalized = bits(w[1], 13, 1) == 0;
    f.signed_rf_mode = bits(w[1], 14, 1);
    f.index_rounded = bits(w[1], 15, 1) != 0;
    f.format = bits(w[1], 16, 6);
    f.exp_adjust = sbits(w[1], 24, 6);
    f.is_mini = bits(w[1], 30, 1) != 0;
    f.predicated = bits(w[1], 31, 1) != 0;
    f.stride = bits(w[2], 0, 8);
    f.offset = sbits(w[2], 8, 23);
    f.pred_condition = bits(w[2], 31, 1) != 0;
    return f;
}

Texture_Fetch tfetch_decode(const u32 w[3]) {
    Texture_Fetch f = {};
    f.op = (Fetch_Op)bits(w[0], 0, 5);
    f.src_reg = bits(w[0], 5, 6);
    f.src_rel = bits(w[0], 11, 1) != 0;
    f.dst_reg = bits(w[0], 12, 6);
    f.dst_rel = bits(w[0], 18, 1) != 0;
    f.fetch_valid_only = bits(w[0], 19, 1) != 0;
    f.const_index = bits(w[0], 20, 5);
    f.unnormalized = bits(w[0], 25, 1) != 0;
    f.src_swz = bits(w[0], 26, 6);
    f.dst_swz = bits(w[1], 0, 12);
    f.mag_filter = bits(w[1], 12, 2);
    f.min_filter = bits(w[1], 14, 2);
    f.mip_filter = bits(w[1], 16, 2);
    f.aniso_filter = bits(w[1], 18, 3);
    // arbitrary filter 21..23
    f.vol_mag_filter = bits(w[1], 24, 2);
    f.vol_min_filter = bits(w[1], 26, 2);
    f.use_comp_lod = bits(w[1], 28, 1) != 0;
    f.use_reg_lod = bits(w[1], 29, 1) != 0;
    f.predicated = bits(w[1], 31, 1) != 0;
    f.use_reg_gradients = bits(w[2], 0, 1) != 0;
    f.sample_location = bits(w[2], 1, 1);
    f.lod_bias = sbits(w[2], 2, 7);
    f.dimension = bits(w[2], 14, 2);
    f.offset_x = sbits(w[2], 16, 5);
    f.offset_y = sbits(w[2], 21, 5);
    f.offset_z = sbits(w[2], 26, 5);
    f.pred_condition = bits(w[2], 31, 1) != 0;
    return f;
}

// Xenos vertex formats (xenos.h VertexFormat)
Str vertex_format_name(u32 f) {
    switch (f) {
    case 6: return S("8_8_8_8");
    case 7: return S("2_10_10_10");
    case 16: return S("10_11_11");
    case 17: return S("11_11_10");
    case 25: return S("16_16");
    case 26: return S("16_16_16_16");
    case 31: return S("16_16_FLOAT");
    case 32: return S("16_16_16_16_FLOAT");
    case 33: return S("32");
    case 34: return S("32_32");
    case 35: return S("32_32_32_32");
    case 36: return S("32_FLOAT");
    case 37: return S("32_32_FLOAT");
    case 38: return S("32_32_32_32_FLOAT");
    case 57: return S("32_32_32_FLOAT");
    }
    return S("unknown");
}

// components a vertex format provides
int vertex_format_components(u32 f) {
    switch (f) {
    case 33: case 36: return 1;
    case 25: case 31: case 34: case 37: return 2;
    case 16: case 17: case 57: return 3;
    case 6: case 7: case 26: case 32: case 35: case 38: return 4;
    }
    return 0;
}

// dwords per element
int vertex_format_dwords(u32 f) {
    switch (f) {
    case 6: case 7: case 16: case 17: case 25: case 31: case 33: case 36: return 1;
    case 26: case 32: case 34: case 37: return 2;
    case 57: return 3;
    case 35: case 38: return 4;
    }
    return 0;
}

Str decl_usage_name(u32 usage) {
    static const char *const names[14] = {"Position", "Blend_Weight", "Blend_Indices", "Normal", "PSize", "Texcoord", "Tangent",
                                          "Binormal", "Tess_Factor", "PositionT", "Color", "Fog", "Depth", "Sample"};
    if (usage < 14) return S(names[usage]);
    return tfmt("%%!(BAD ENUM VALUE=%d)", usage);
}

} // namespace xenos
