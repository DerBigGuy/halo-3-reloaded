// The SPIR-V translation's state, shared by translate.cpp (control flow, ALU) and io.cpp (stage interface, fetches,
// memory export). Internal to xenos_spirv.
#ifndef PORT_TOOLS_XENOS_SPIRV_TRANSLATE_H
#define PORT_TOOLS_XENOS_SPIRV_TRANSLATE_H

#include "spirv.h"

namespace xenos {

struct T {
    Builder b;
    Container *c;
    Program *p;
    Stage stage;
    Exec_Model model;
    bool abi6;
    bool views; // ABI 7: vertex streams and memexport destinations as set 2's storage buffers
    Meta meta;
    Str err;
    // types
    u32 t_v4, t_f, t_u, t_i, t_b;
    u32 t_pf_v4; // pointer Function vec4
    // state variables
    u32 v_r;
    u32 mask_pixel_position, mask_pixel_scale; // scanline grid coordinates and grid pixels per host pixel
    Array<u32> v_regs; // one Function variable per register when nothing indexes the register file
    u32 n_regs;
    u32 v_ps, v_pred, v_a0, v_al, v_lc, v_pc, v_lod, v_grad_h, v_grad_v;
    u32 v_o; // VS interpolator exports o0..o15 (Function array)
    u32 v_opos, v_opts;
    u32 v_oc; // PS oC0..3
    u32 v_odepth;
    u32 v_ea;
    u32 v_em;
    u32 v_em_mask;
    // uniforms
    u32 u_sys, u_float, u_bl, u_fetch, u_vf;
    u32 u_push;
    Map<u32, u32> defs;     // c# -> constant vec4
    Map<u32, u32> int_defs; // loop id -> constant
    Map<u32, u32> tex;      // key fetch | dim << 8 -> image variable
    Map<u32, u32> smp;      // key fetch | variant << 8 -> sampler variable
    u32 t_img[4];
    u32 t_smp;
    u32 bindless_images[4];
    u32 bindless_samplers;
    u32 image_offsets[IMAGE_KEY_LIMIT]; // key -> SPIR-V ID of its compact table byte offset
    u32 sampler_offsets[SAMPLER_KEY_LIMIT];
    Array<u32> interface;
    // buffer device address
    u32 t_words_ptr;   // pointer PhysicalStorageBuffer to struct { uint d[]; }
    u32 t_word_ptr;    // pointer PhysicalStorageBuffer uint
    u32 t_row_ptr;     // pointer PhysicalStorageBuffer vec4
    u32 t_address_sum; // pair of uint (sum, carry)
    // ABI 7: set 2's storage buffer arrays (XeWords streams[16], exports[4]) and pointer StorageBuffer uint
    u32 v_streams, v_exports;
    u32 t_sb_word;
    // control flow
    u32 l_header, l_continue, l_merge, l_sw_merge, l_end;
    Map<isize, u32> case_labels;
    u32 main_fn;
    u32 fn_vdecode, fn_mstore;
    // structured control flow (structure_walk): the dispatcher is not used
    bool structured;
    u32 loop_skip, loop_old_lc, loop_old_al;

    // structure_walk's hooks (translate.cpp)
    Sw_Token sw_if_not_begin(Cf *cf);
    void sw_if_end(Sw_Token f);
    Sw_Token sw_if_not_else_begin(Cf *cf);
    void sw_if_else_middle(Sw_Token f);
    void sw_if_else_end(Sw_Token f);
    Sw_Token sw_loop_begin(Cf *cf);
    void sw_loop_end(Cf *cf, Sw_Token f);
    void sw_emit_cf(Cf *cf, isize ci);
};

// translate.cpp
u32 sys_vec4(T *t, Sys m);
u32 sys_uvec4(T *t, Sys m);
u32 ubo_dword(T *t, u32 v, u32 member, u32 dw);
u32 reg_ptr(T *t, u32 reg, bool rel);
u32 load_operand_raw(T *t, const Operand *o);
u32 splat4(T *t, u32 s);
void store_masked(T *t, u32 ptr, u32 value, u32 mask);
void store_fetch_result(T *t, u32 dst, bool rel, u32 dst_swz, u32 value);
u32 push_load(T *t, Push_Member member, u32 ty);
u32 stage_table_offset(T *t, Push_Member vs_member);
u32 arena_load(T *t, u32 offset, u32 ty, u32 ptr_ty, u32 alignment);

// io.cpp
void stage_inputs(T *t);
void stage_outputs(T *t);
void emit_vfetch(T *t, Instr *in);
void emit_tfetch(T *t, Instr *in);
void declare_bindless(T *t);
void assign_bindless_offsets(T *t);
void memexport_flush(T *t);

} // namespace xenos

#endif
