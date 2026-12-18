// The HLSL translation's state, shared by hlsl.cpp (control flow, ALU) and hlsl_io.cpp (stage interface, fetches,
// memory export, the module text). Internal to xenos_spirv.
#ifndef PORT_TOOLS_XENOS_SPIRV_HLSL_H
#define PORT_TOOLS_XENOS_SPIRV_HLSL_H

#include "xenos.h"

namespace xenos {

// the interface slot of each ABI location (D3D12 interface): 28 float4 slots, locations 0-27
static const u32 HLSL_INTERFACE_SLOTS = 28;

struct H {
    Container *c;
    Program *p;
    Stage stage;
    Exec_Model model;
    Meta meta;
    Str err;
    // text: file-scope declarations (first use order), helper functions, the body of main
    Buf decls, fns, body;
    int indent;
    int tmp;
    u32 n_regs;
    Str mask_pixel_position, mask_pixel_scale;
    bool reg_array; // aL-relative temp addressing: `float4 r[64]`, else r0..rN
    Map<u32, u32> int_defs;
    Map<u32, bool> tex;
    Map<u32, bool> smp;
    bool structured;
    bool dispatch;
    bool open; // dispatcher: the current position is reachable (a jump did not just leave it)
    bool fn_vdecode, fn_mstore, fn_gamma;

    // structure_walk's hooks (hlsl.cpp)
    Sw_Token sw_if_not_begin(Cf *cf);
    void sw_if_end(Sw_Token f);
    Sw_Token sw_if_not_else_begin(Cf *cf);
    void sw_if_else_middle(Sw_Token f);
    void sw_if_else_end(Sw_Token f);
    Sw_Token sw_loop_begin(Cf *cf);
    void sw_loop_end(Cf *cf, Sw_Token f);
    void sw_emit_cf(Cf *cf, isize ci);
};

static const char *const XYZW_STR[4] = {"x", "y", "z", "w"};

// a line of main's body at the current indentation (formats as tfmt)
template <typename... A> static inline void hl_line(H *h, const char *f, const A &...a) {
    for (int i = 0; i < h->indent; i++) h->body.byte('\t');
    sb_fmt(&h->body, f, a...);
    h->body.byte('\n');
}
template <typename... A> static inline void hl_open(H *h, const char *f, const A &...a) {
    hl_line(h, f, a...);
    h->indent += 1;
}
static inline void hl_close(H *h, const char *s = "}") {
    h->indent -= 1;
    hl_line(h, "%s", s);
}

// hlsl.cpp
Str hl_tmp(H *h, const char *ty, Str expr);
static inline Str hl_tmp(H *h, const char *ty, const char *expr) { return hl_tmp(h, ty, S(expr)); }
Str hl_flit(float v);
Str hl_ulit(u32 v);
Str hl_splat(int n, float v);
Str hl_comp(Str v, u32 k);
Str hl_reg(H *h, u32 reg, bool rel);
Str hl_operand_raw(H *h, const Operand *o);
void hl_store_masked(H *h, Str lv, Str value, u32 mask);
void hl_store_fetch_result(H *h, u32 dst, bool rel, u32 dst_swz, Str value);
Str hl_profile(Exec_Model m);

// hlsl_io.cpp
void hl_stage_inputs(H *h);
void hl_stage_outputs(H *h);
void hl_emit_vfetch(H *h, Instr *in);
void hl_emit_tfetch(H *h, Instr *in);
void hl_memexport_flush(H *h);
Str hl_assemble(H *h);

} // namespace xenos

#endif
