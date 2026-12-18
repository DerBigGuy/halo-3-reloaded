// Minimal SPIR-V 1.6 module builder: logical sections, type / constant deduplication, a linear function body with
// a separate variable block for the entry block (OpVariable Function must come first). SPIR-V 1.5 (Vulkan 1.2) on
// request (Builder.version): the module then declares the extensions of what 1.6 has in core.
#ifndef PORT_TOOLS_XENOS_SPIRV_SPIRV_H
#define PORT_TOOLS_XENOS_SPIRV_SPIRV_H

#include "xenos.h"

// std::initializer_list is the compiler's (braced lists build one), but its header comes with the C++ library, which a
// target without one (a bare Windows sysroot) lacks: declare it there, laid out as libc++ and libstdc++ do.
#if __has_include(<initializer_list>)
#include <initializer_list>
#else
namespace std {
template <class E> class initializer_list {
    const E *b;
    size_t n;
    constexpr initializer_list(const E *b_, size_t n_) : b(b_), n(n_) {}

public:
    constexpr initializer_list() : b(nullptr), n(0) {}
    constexpr size_t size() const { return n; }
    constexpr const E *begin() const { return b; }
    constexpr const E *end() const { return b + n; }
};
} // namespace std
#endif

namespace xenos {

enum Op : u16 {
    OpNop = 0, OpName = 5, OpMemberName = 6, OpExtension = 10, OpExtInstImport = 11, OpExtInst = 12, OpMemoryModel = 14,
    OpEntryPoint = 15, OpExecutionMode = 16, OpCapability = 17, OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21,
    OpTypeFloat = 22, OpTypeVector = 23, OpTypeImage = 25, OpTypeSampler = 26, OpTypeSampledImage = 27, OpTypeArray = 28,
    OpTypeRuntimeArray = 29, OpTypeStruct = 30, OpTypePointer = 32, OpTypeFunction = 33, OpConstantTrue = 41,
    OpConstantFalse = 42, OpConstant = 43, OpConstantComposite = 44, OpSpecConstantTrue = 48, OpSpecConstantFalse = 49,
    OpSpecConstant = 50, OpSpecConstantOp = 52, OpFunction = 54, OpFunctionEnd = 56, OpVariable = 59, OpLoad = 61,
    OpStore = 62, OpAccessChain = 65, OpDecorate = 71, OpMemberDecorate = 72, OpVectorExtractDynamic = 77,
    OpVectorShuffle = 79, OpCompositeConstruct = 80, OpCompositeExtract = 81, OpCompositeInsert = 82, OpSampledImage = 86,
    OpImageSampleImplicitLod = 87, OpImageSampleExplicitLod = 88, OpImageQuerySizeLod = 103, OpImageQueryLod = 105,
    OpConvertFToU = 109, OpConvertFToS = 110, OpConvertSToF = 111, OpConvertUToF = 112, OpBitcast = 124, OpSNegate = 126,
    OpFNegate = 127, OpIAdd = 128, OpFAdd = 129, OpISub = 130, OpFSub = 131, OpIMul = 132, OpFMul = 133, OpUDiv = 134,
    OpFDiv = 136, OpUMod = 137, OpVectorTimesScalar = 142, OpDot = 148, OpIAddCarry = 149, OpAny = 154, OpAll = 155,
    OpIsNan = 156, OpLogicalOr = 166, OpLogicalAnd = 167, OpLogicalNot = 168, OpSelect = 169, OpIEqual = 170,
    OpINotEqual = 171, OpUGreaterThan = 172, OpSGreaterThan = 173, OpUGreaterThanEqual = 174, OpSGreaterThanEqual = 175,
    OpULessThan = 176, OpSLessThan = 177, OpULessThanEqual = 178, OpSLessThanEqual = 179, OpFOrdEqual = 180,
    OpFUnordNotEqual = 183, OpFOrdLessThan = 184, OpFOrdGreaterThan = 186, OpFOrdLessThanEqual = 188,
    OpFOrdGreaterThanEqual = 190, OpShiftRightLogical = 194, OpShiftRightArithmetic = 195, OpShiftLeftLogical = 196,
    OpBitwiseOr = 197, OpBitwiseXor = 198, OpBitwiseAnd = 199, OpNot = 200, OpBitFieldInsert = 201,
    OpBitFieldSExtract = 202, OpBitFieldUExtract = 203, OpDPdx = 207, OpDPdy = 208, OpFwidth = 209, OpEmitVertex = 218,
    OpEndPrimitive = 219, OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248, OpBranch = 249,
    OpBranchConditional = 250, OpSwitch = 251, OpReturn = 253, OpReturnValue = 254, OpUnreachable = 255,
    OpFunctionParameter = 55, OpFunctionCall = 57, OpDemoteToHelperInvocation = 5380,
};

// GLSL.std.450
enum GLSL : u32 {
    GLSL_Trunc = 3, GLSL_FAbs = 4, GLSL_Floor = 8, GLSL_Fract = 10, GLSL_Sin = 13, GLSL_Cos = 14, GLSL_Exp2 = 29,
    GLSL_Log2 = 30, GLSL_Sqrt = 31, GLSL_InverseSqrt = 32, GLSL_FMin = 37, GLSL_FMax = 40, GLSL_UMax = 41,
    GLSL_FClamp = 43, GLSL_SClamp = 45, GLSL_FMix = 46, GLSL_NMin = 79, GLSL_NMax = 80, GLSL_NClamp = 81,
    GLSL_PackHalf2x16 = 58, GLSL_UnpackHalf2x16 = 62, GLSL_Ldexp = 53, GLSL_Length = 66, GLSL_Normalize = 69,
};

enum Storage_Class : u32 {
    SC_UniformConstant = 0, SC_Input = 1, SC_Uniform = 2, SC_Output = 3, SC_Private = 6, SC_Function = 7,
    SC_PushConstant = 9, SC_StorageBuffer = 12, SC_PhysicalStorageBuffer = 5349,
};

enum Decoration : u32 {
    Dec_SpecId = 1, Dec_Block = 2, Dec_ArrayStride = 6, Dec_BuiltIn = 11, Dec_NoPerspective = 13, Dec_Flat = 14,
    Dec_Centroid = 16, Dec_Invariant = 18, Dec_Restrict = 19, Dec_Aliased = 20, Dec_NonWritable = 24,
    Dec_NonReadable = 25, Dec_Location = 30, Dec_Binding = 33, Dec_DescriptorSet = 34, Dec_Offset = 35,
    Dec_NoContraction = 42,
};

enum BuiltIn : u32 {
    BI_Position = 0, BI_PointSize = 1, BI_VertexIndex = 42, BI_InstanceIndex = 43, BI_FragCoord = 15,
    BI_PointCoord = 16, BI_FrontFacing = 17, BI_FragDepth = 22, BI_GlobalInvocationId = 28,
};

struct Type_Key {
    u32 op;
    u32 a[8];
};
struct Const_Key {
    u32 type;
    u32 n;
    u32 v[4];
    u32 spec;
};

// A list of ids / literals: a braced list or a slice. The elements of a braced list are evaluated in order (and
// live until the end of the full expression). Nothing of the C++ standard library is linked.
struct Ids {
    const u32 *p;
    isize n;
    Ids() : p(nullptr), n(0) {}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winit-list-lifetime"
#endif
    Ids(std::initializer_list<u32> l) : p(l.begin()), n((isize)l.size()) {}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
    template <size_t N> Ids(const u32 (&a)[N]) : p(a), n((isize)N) {}
    Ids(const u32 *p_, isize n_) : p(p_), n(n_) {}
    Ids(const Array<u32> &a) : p(a.data), n(a.len) {}
    Ids(Slice<u32> s) : p(s.data), n(s.len) {}
};

struct Builder {
    u32 version; // SPIRV_VERSION_*; 0: 1.6
    u32 bound;
    Array<u32> capabilities, extensions, imports, memory_model, entry_points, exec_modes, debug, annotations;
    Array<u32> globals; // types, constants, global variables
    Array<u32> fn_vars;
    Array<u32> body;
    Array<u32> funcs; // helper functions, after main
    Map<Type_Key, u32> types;
    Map<Const_Key, u32> consts;
    u32 glsl;
    bool block_open; // the current block has not been terminated
    // frequently used ids
    u32 t_void, t_bool, t_int, t_uint, t_float;
    u32 t_vec[5]; // float vectors 1..4 (index 1 = float)
    u32 t_uvec[5];
    u32 t_ivec[5];
    u32 t_bvec[5];
};

static inline u32 id(Builder *b) {
    b->bound += 1;
    return b->bound;
}

static inline void emitv(Array<u32> *s, Op op, Ids head, Ids tail) {
    s->push((u32)(head.n + tail.n + 1) << 16 | (u32)op);
    s->append(head.p, head.n);
    s->append(tail.p, tail.n);
}
static inline void emit(Array<u32> *s, Op op, Ids args = Ids()) { emitv(s, op, args, Ids()); }

// string literal words
static inline Array<u32> str_words(Str s) {
    Array<u32> out = {};
    isize n = s.n / 4 + 1;
    for (isize i = 0; i < n; i++) {
        u32 w = 0;
        for (isize k = 0; k < 4; k++) {
            isize j = 4 * i + k;
            if (j < s.n) w |= (u32)(u8)s.p[j] << (u32)(8 * k);
        }
        out.push(w);
    }
    return out;
}

u32 type_get(Builder *b, Op op, Ids args = Ids());
void builder_init(Builder *b);
void builder_destroy(Builder *b);
static inline u32 type_ptr(Builder *b, Storage_Class sc, u32 t) { return type_get(b, OpTypePointer, {(u32)sc, t}); }
u32 type_array(Builder *b, u32 elem, u32 n, u32 stride = 0);
u32 type_struct(Builder *b, Ids members); // a new (never deduplicated) struct type
static inline u32 type_vec(Builder *b, int n) { return b->t_vec[n]; }
u32 const_scalar(Builder *b, u32 t, u32 v);
static inline u32 const_u32(Builder *b, u32 v) { return const_scalar(b, b->t_uint, v); }
static inline u32 const_i32(Builder *b, i32 v) { return const_scalar(b, b->t_int, (u32)v); }
static inline u32 f32_bits(float v) {
    u32 u;
    memcpy(&u, &v, 4);
    return u;
}
static inline float bits_f32(u32 u) {
    float v;
    memcpy(&v, &u, 4);
    return v;
}
static inline u32 const_f32(Builder *b, float v) { return const_scalar(b, b->t_float, f32_bits(v)); }
static inline u32 const_f32_bits(Builder *b, u32 v) { return const_scalar(b, b->t_float, v); }
u32 const_bool(Builder *b, bool v);
u32 const_composite(Builder *b, u32 t, Ids parts);
u32 const_vec4(Builder *b, float x, float y, float z, float w);
u32 const_vec4_bits(Builder *b, const u32 v[4]);
u32 const_splat(Builder *b, int n, float v);
u32 const_usplat(Builder *b, int n, u32 v);
u32 spec_u32(Builder *b, u32 spec_id, u32 default_value);
u32 spec_bool(Builder *b, u32 spec_id, bool default_value);
void capability(Builder *b, u32 c);
static inline void decorate(Builder *b, u32 target, Decoration d, Ids args = Ids()) {
    u32 head[2] = {target, (u32)d};
    emitv(&b->annotations, OpDecorate, head, args);
}
static inline void member_decorate(Builder *b, u32 t, u32 member, Decoration d, Ids args = Ids()) {
    u32 head[3] = {t, member, (u32)d};
    emitv(&b->annotations, OpMemberDecorate, head, args);
}
void name(Builder *b, u32 target, Str s);
void member_name(Builder *b, u32 t, u32 member, Str s);
u32 global_var(Builder *b, Storage_Class sc, u32 t);
u32 global_var_init(Builder *b, Storage_Class sc, u32 t, u32 init);
u32 local_var(Builder *b, u32 t, u32 init = 0);

// ---- function body ----

static inline u32 op1(Builder *b, Op op, u32 t, Ids args = Ids()) {
    u32 r = id(b);
    b->body.push((u32)(args.n + 3) << 16 | (u32)op);
    b->body.push(t);
    b->body.push(r);
    b->body.append(args.p, args.n);
    return r;
}
static inline void op0(Builder *b, Op op, Ids args = Ids()) {
    b->body.push((u32)(args.n + 1) << 16 | (u32)op);
    b->body.append(args.p, args.n);
}
static inline u32 ext(Builder *b, u32 t, GLSL f, Ids args) {
    u32 r = id(b);
    b->body.push((u32)(args.n + 5) << 16 | (u32)OpExtInst);
    b->body.push(t);
    b->body.push(r);
    b->body.push(b->glsl);
    b->body.push((u32)f);
    b->body.append(args.p, args.n);
    return r;
}
// arithmetic that must not be fused or reordered (NoContraction, as Xenia does for invariance across passes)
static inline u32 arith(Builder *b, Op op, u32 t, u32 x, u32 y) {
    u32 r = op1(b, op, t, {x, y});
    decorate(b, r, Dec_NoContraction);
    return r;
}
static inline u32 load(Builder *b, u32 t, u32 ptr) { return op1(b, OpLoad, t, {ptr}); }
static inline void store(Builder *b, u32 ptr, u32 v) { op0(b, OpStore, {ptr, v}); }
static inline u32 access(Builder *b, u32 t_ptr, u32 base, Ids idx) {
    u32 r = id(b);
    b->body.push((u32)(idx.n + 4) << 16 | (u32)OpAccessChain);
    b->body.push(t_ptr);
    b->body.push(r);
    b->body.push(base);
    b->body.append(idx.p, idx.n);
    return r;
}
static inline u32 extract(Builder *b, u32 t, u32 v, u32 i) { return op1(b, OpCompositeExtract, t, {v, i}); }
static inline u32 select(Builder *b, u32 t, u32 c, u32 x, u32 y) { return op1(b, OpSelect, t, {c, x, y}); }
static inline u32 bitcast(Builder *b, u32 t, u32 v) { return op1(b, OpBitcast, t, {v}); }

static inline void label(Builder *b, u32 l) {
    op0(b, OpLabel, {l});
    b->block_open = true;
}
static inline void branch(Builder *b, u32 target) {
    if (!b->block_open) return;
    op0(b, OpBranch, {target});
    b->block_open = false;
}
static inline void branch_cond(Builder *b, u32 c, u32 t, u32 f) {
    op0(b, OpBranchConditional, {c, t, f});
    b->block_open = false;
}

// structured if: returns the merge label; the then-block is current
struct If {
    u32 merge;
    u32 else_;
};
static inline If if_begin(Builder *b, u32 cond) {
    u32 then = id(b);
    u32 merge = id(b);
    op0(b, OpSelectionMerge, {merge, 0});
    branch_cond(b, cond, then, merge);
    label(b, then);
    return If{merge, 0};
}
static inline void if_end(Builder *b, If f) {
    branch(b, f.merge);
    label(b, f.merge);
}

struct If_Else {
    u32 else_;
    u32 merge;
};
static inline If_Else if_else_begin(Builder *b, u32 cond) {
    u32 then = id(b);
    If_Else f;
    f.else_ = id(b);
    f.merge = id(b);
    op0(b, OpSelectionMerge, {f.merge, 0});
    branch_cond(b, cond, then, f.else_);
    label(b, then);
    return f;
}
static inline void if_else_middle(Builder *b, If_Else f) {
    branch(b, f.merge);
    label(b, f.else_);
}
static inline void if_else_end(Builder *b, If_Else f) {
    branch(b, f.merge);
    label(b, f.merge);
}

// assemble the module
Array<u32> builder_finish(Builder *b);

// ---- helper functions (emitted into `funcs` while main is being built) ----

struct Helper {
    u32 id;
    u32 params[4];
    Array<u32> saved_body;
    bool saved_open;
};
Helper helper_begin(Builder *b, u32 ret, Ids param_types);
u32 helper_var(Builder *b, u32 t); // a Function variable in the helper's entry block (call right after helper_begin)
void helper_end(Builder *b, Helper *h);
static inline u32 call(Builder *b, u32 ret, u32 f, Ids args) {
    u32 r = id(b);
    b->body.push((u32)(args.n + 4) << 16 | (u32)OpFunctionCall);
    b->body.push(ret);
    b->body.push(r);
    b->body.push(f);
    b->body.append(args.p, args.n);
    return r;
}

} // namespace xenos

#endif
