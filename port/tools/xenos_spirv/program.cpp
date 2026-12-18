// A decoded shader program: the control flow, every ALU / fetch instruction reached from it, and the facts the
// translators need. Also the structure helpers of structure_walk (xenos.h).
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "xenos.h"

namespace xenos {

static void use_temp(Program *p, int r, bool rel) {
    if (r > p->max_temp) p->max_temp = r;
    if (rel) {
        p->temp_rel = true;
        p->uses_aL = true;
    }
}

static void use_operand(Program *p, const Operand *o) {
    if (o->is_temp) {
        use_temp(p, (int)o->reg, o->rel != 0);
    } else {
        if ((int)o->reg > p->max_float_const) p->max_float_const = (int)o->reg;
        if (o->rel != 0) {
            p->const_rel = true;
            if (o->rel == 2) p->uses_a0 = true;
            else p->uses_aL = true;
        }
    }
}

static void note_unfed(Program *p, const Instr *in, u64 *written) {
    u64 reads = 0;
    switch (in->kind) {
    case Instr_Alu: {
        const Alu *a = &in->alu;
        for (int i = 0; i < (int)vec_op_operands[a->vec_op]; i++)
            if (a->vec_src[i].is_temp) reads |= 1ull << a->vec_src[i].reg;
        for (int i = 0; i < a->sca_src_count; i++)
            if (a->sca_src[i].is_temp) reads |= 1ull << a->sca_src[i].reg;
        p->unfed_reads |= reads & ~*written;
        if (!a->is_export) {
            if (alu_vec_result_mask(a) != 0) *written |= 1ull << a->vec_dest;
            if (alu_sca_result_mask(a) != 0) *written |= 1ull << a->sca_dest;
        }
        break;
    }
    case Instr_Vfetch:
        p->unfed_reads |= (1ull << in->vf_full.src_reg) & ~*written;
        *written |= 1ull << in->vf.dst_reg;
        break;
    case Instr_Tfetch:
        p->unfed_reads |= (1ull << in->tf.src_reg) & ~*written;
        if (in->tf.op != Fetch_Set_Tex_Lod && in->tf.op != Fetch_Set_Grad_H && in->tf.op != Fetch_Set_Grad_V)
            *written |= 1ull << in->tf.dst_reg;
        break;
    }
}

bool program_build(Container *c, Program *p) {
    *p = Program{};
    p->stage = c->stage;
    p->max_temp = -1;
    p->max_float_const = -1;
    p->cf = cf_program(c->ucode);
    p->labels.resize(p->cf.len);
    p->exec_first.resize(p->cf.len);
    Vertex_Fetch last_full = {};
    u64 written = c->stage == Stage_Vertex ? 1 : 0;
    if (c->stage == Stage_Pixel)
        for (const Interpolator &v : c->interpolators) written |= 1ull << v.reg;
    bool have_full = false;
    u32 n_slots = (u32)(c->ucode.len / 3);
    for (isize ci = 0; ci < p->cf.len; ci++) {
        Cf *cf = &p->cf[ci];
        p->exec_first[ci] = -1;
        switch (cf->op) {
        case Cf_Loop_Start:
            if ((isize)cf->address < p->labels.len) p->labels[cf->address] = true;
            if (ci + 1 < p->labels.len) p->labels[ci + 1] = true;
            p->has_labels = true;
            p->uses_aL = true;
            break;
        case Cf_Loop_End:
            if ((isize)cf->address < p->labels.len) p->labels[cf->address] = true;
            if (ci + 1 < p->labels.len) p->labels[ci + 1] = true;
            p->has_labels = true;
            break;
        case Cf_Cond_Jmp: case Cf_Cond_Call:
            if ((isize)cf->address >= p->labels.len) {
                p->error = S("jump target outside the control flow program");
                return false;
            }
            p->labels[cf->address] = true;
            if (ci + 1 < p->labels.len) p->labels[ci + 1] = true;
            p->has_labels = true;
            if (cf->predicated && !cf->unconditional) p->uses_pred = true;
            break;
        case Cf_Cond_Exec_Pred: case Cf_Cond_Exec_Pred_End:
            p->uses_pred = true;
            break;
        case Cf_Alloc:
            if (cf->alloc_type == 3) p->memexport = true;
            break;
        default:
            break;
        }
        if (!cf_is_exec(cf->op)) continue;
        p->exec_first[ci] = p->instrs.len;
        for (u32 k = 0; k < cf->count; k++) {
            u32 addr = cf->address + k;
            if (addr >= n_slots) {
                p->error = S("exec reads past the microcode");
                return false;
            }
            u32 seq = (cf->sequence >> (2 * k)) & 3;
            Instr in = {};
            in.address = addr;
            in.serialize = (seq & 2) != 0;
            in.w[0] = c->ucode[3 * addr];
            in.w[1] = c->ucode[3 * addr + 1];
            in.w[2] = c->ucode[3 * addr + 2];
            if (seq & 1) {
                if (fetch_op(in.w) == Fetch_Vertex_Fetch) {
                    in.kind = Instr_Vfetch;
                    in.vf = vfetch_decode(in.w);
                    if (!in.vf.is_mini) {
                        last_full = in.vf;
                        have_full = true;
                    }
                    in.vf_full = last_full;
                    if (in.vf.is_mini && !have_full) {
                        p->error = S("vfetch_mini without a preceding vfetch_full");
                        return false;
                    }
                    p->vfetch_count += 1;
                    use_temp(p, (int)in.vf_full.src_reg, in.vf_full.src_rel);
                    use_temp(p, (int)in.vf.dst_reg, in.vf.dst_rel);
                    if (in.vf.predicated) p->uses_pred = true;
                } else {
                    in.kind = Instr_Tfetch;
                    in.tf = tfetch_decode(in.w);
                    p->tfetch_count += 1;
                    use_temp(p, (int)in.tf.src_reg, in.tf.src_rel);
                    use_temp(p, (int)in.tf.dst_reg, in.tf.dst_rel);
                    if (in.tf.predicated) p->uses_pred = true;
                }
            } else {
                in.kind = Instr_Alu;
                in.alu = alu_decode(in.w);
                Alu *a = &in.alu;
                if (a->predicated) p->uses_pred = true;
                int nv = (int)vec_op_operands[a->vec_op];
                for (int i = 0; i < nv; i++) use_operand(p, &a->vec_src[i]);
                for (int i = 0; i < a->sca_src_count; i++) use_operand(p, &a->sca_src[i]);
                if (a->is_export) {
                    p->exports |= 1ull << a->vec_dest;
                    if (a->vec_dest >= EXPORT_ADDRESS && a->vec_dest <= EXPORT_DATA0 + 4) p->memexport = true;
                } else {
                    if (alu_vec_result_mask(a) != 0) use_temp(p, (int)a->vec_dest, a->vec_dest_rel);
                    if (alu_sca_result_mask(a) != 0) use_temp(p, (int)a->sca_dest, a->sca_dest_rel);
                }
                switch (a->vec_op) {
                case Vec_Kill_Eq: case Vec_Kill_Gt: case Vec_Kill_Ge: case Vec_Kill_Ne: p->kills = true; break;
                case Vec_Max_A: p->uses_a0 = true; break;
                case Vec_Setp_Eq_Push: case Vec_Setp_Ne_Push: case Vec_Setp_Gt_Push: case Vec_Setp_Ge_Push:
                    p->uses_pred = true;
                    break;
                default: break;
                }
                switch (a->sca_op) {
                case Sca_Kills_Eq: case Sca_Kills_Gt: case Sca_Kills_Ge: case Sca_Kills_Ne: case Sca_Kills_One:
                    p->kills = true;
                    break;
                case Sca_Max_As: case Sca_Max_Asf: p->uses_a0 = true; break;
                case Sca_Setp_Eq: case Sca_Setp_Ne: case Sca_Setp_Gt: case Sca_Setp_Ge: case Sca_Setp_Inv:
                case Sca_Setp_Pop: case Sca_Setp_Clr: case Sca_Setp_Rstr:
                    p->uses_pred = true;
                    break;
                default: break;
                }
            }
            note_unfed(p, &in, &written);
            p->instrs.push(in);
        }
    }
    return true;
}

void program_destroy(Program *p) {
    p->cf.free_all();
    p->instrs.free_all();
    p->exec_first.free_all();
    p->labels.free_all();
}

// ---- structure_walk's helpers ----

// No cf outside [owner_lo, owner_hi] but `except` transfers control to a cf in [lo, hi).
bool structure_no_entry(Program *p, isize owner_lo, isize owner_hi, isize lo, isize hi, isize except) {
    for (isize j = 0; j < p->cf.len; j++) {
        const Cf &cf = p->cf[j];
        if ((j >= owner_lo && j <= owner_hi) || j == except) continue;
        isize target = -1;
        switch (cf.op) {
        case Cf_Cond_Jmp: target = (isize)cf.address; break;
        case Cf_Loop_Start: target = (isize)cf.address; break; // the skip address (after its loop_end)
        case Cf_Loop_End: target = (isize)cf.address; break;   // the body
        case Cf_Cond_Call: target = (isize)cf.address; break;
        default: break;
        }
        if (target >= lo && target < hi) return false;
    }
    return true;
}

// Whether anything after cf index i would execute an instruction or transfer control.
bool structure_tail_empty(Program *p, isize i) {
    for (isize k = i + 1; k < p->cf.len; k++) {
        switch (p->cf[k].op) {
        case Cf_Nop: case Cf_Alloc: case Cf_Mark_Vs_Fetch_Done: break;
        default:
            if (cf_is_exec(p->cf[k].op) && p->cf[k].count == 0) continue;
            return false;
        }
    }
    return true;
}

} // namespace xenos
