// port/tools/xenos_spirv: the ahead-of-time Xenos (Xbox 360 GPU) microcode translator: SPIR-V for Vulkan (translate.cpp,
// io.cpp, helpers.cpp) and HLSL for DXC / d3dcompiler (hlsl.cpp, hlsl_io.cpp, hlsl_helpers.cpp), both from the same
// decoded program (container.cpp, ucode.cpp, program.cpp) and structured control flow (structure_walk below).
// port/tools/shaderpack builds the shader packs with it.
//
// The ids of a SPIR-V module are allocated as the code is emitted, so a translation must emit in one fixed order:
// where two arguments of a call both emit, they are evaluated into locals first (port/tools/common/tool.h).
#ifndef PORT_TOOLS_XENOS_SPIRV_XENOS_H
#define PORT_TOOLS_XENOS_SPIRV_XENOS_H

#include "../common/tool.h"

namespace xenos {

// ---- the binding contract (abi) ----
//
// The ABI 5 Vulkan layout between translated Xenos shaders and port/sdk/d3d/vulkan_device.cpp.
//
// set 0 — per-draw constants (UNIFORM_BUFFER, all stages; ring slices, ideally UNIFORM_BUFFER_DYNAMIC):
//   binding 0  XeSystem       system constants (struct below, SYS_SIZE bytes)
//   binding 1  XeFloatVS      vec4 c[256]   (D3DDevice m_Constants.VertexShaderF, verbatim)
//   binding 2  XeFloatPS      vec4 c[256]   (m_Constants.PixelShaderF, verbatim)
//   binding 3  XeBoolLoop     uvec4 b[2] (256 bool bits: VS 0-127, PS 128-255), uvec4 i[8] (32 loop constants:
//                             VS i0-15, PS i16-31; count | start << 8 | step << 16)
//   binding 4  XeFetch        uvec4 f[48]  the 32 Xenos texture fetch constants (6 dwords each, GPUTEXTURE_FETCH_
//                             CONSTANT as the D3D runtime keeps them; the shader reads sizes and exp_adjust)
//   binding 5  XeVertexFetch  the vertex declaration the D3D runtime would patch into the vfetch instructions:
//                             uvec4 stream[16] {address lo, address hi (VkDeviceAddress of vertex 0 of the stream),
//                             size in bytes, stride in bytes | endian << 16 (Xenos Endian: 0 none, 1 8in16, 2 8in32,
//                             3 16in32)}, uvec4 element[32] {stream, offset in bytes, Xenos VertexFormat,
//                             flags: bit 0 signed, bit 1 integer (unnormalized), bit 2 signed RF "no zero", bit 3
//                             declaration swizzle valid, bits 8-15 exp_adjust (int8), bits 16-27 the declaration
//                             type swizzle (VF_*)} — element k = the VS's k-th vertex element (container order)
// set 1 — textures and samplers (fragment + vertex + compute):
//   binding  0 + n   texture2D       tfetch1D/2D on fetch constant n (0..31)
//   binding 32 + n   texture3D       tfetch3D when the fetch constant is 3D
//   binding 64 + n   textureCube     tfetchCube
//   binding 96 + n   texture2DArray  tfetch3D when the fetch constant is stacked 2D
//   binding 128 + 32 v + n  sampler  variant v (Sampler_Variant: fetch constant, point, point+mip point, linear,
//                            linear+mip linear, no aniso); mipLodBias = the fetch constant LOD bias
// No set 2: vertex streams and memexport destinations are reached by buffer device address (Vulkan 1.3 core).
// No push constants. Specialization constants: none required.
//
// ABI 7 (ABI_VERSION_VIEWS) is ABI 5 for devices without bufferDeviceAddress (Vulkan 1.2, GCN1): the same sets 0 and 1,
// SPIR-V 1.5, and the memory of the D3D12 section below as storage buffers instead of device addresses:
// set 2 — guest memory (STORAGE_BUFFER, whole buffers, raw dwords; xenos_spirv_abi.h XE_SET_MEMORY):
//   binding 0  XeWords streams[16]  NonWritable: XeVertexFetch.stream[s] reads streams[s] (stream.x = the byte offset of
//                                   vertex 0 in it, y unused; z / w as above)
//   binding 1  XeWords exports[4]   XeSystem.memexport entry e writes exports[e] at byte offset entry.z + dwords * 4
// Both arrays are indexed by a dynamically uniform value (shaderStorageBufferArrayDynamicIndexing).
//
// Interface locations (VS outputs / PS inputs) come from the container semantics, not from o# / r# numbers, so any
// VS links with any PS without the D3D runtime's export patching:
//   TEXCOORD0-15 -> 0-15, COLOR0-3 -> 16-19, POSITION n -> 20 + n%4, NORMAL n -> 24 + n%2, TANGENT -> 26,
//   BINORMAL -> 27, BLENDWEIGHT -> 28, BLENDINDICES -> 29, FOG -> 30, other -> 31.
// PS colour outputs: oC0-3 -> Location 0-3; oDepth -> FragDepth.

enum : u32 {
    SET_CONSTANTS = 0,
    SET_TEXTURES = 1,

    BINDING_SYSTEM = 0,
    BINDING_FLOAT_VS = 1,
    BINDING_FLOAT_PS = 2,
    BINDING_BOOL_LOOP = 3,
    BINDING_FETCH = 4,
    BINDING_VERTEX_FETCH = 5,

    BINDING_TEX_2D = 0,
    BINDING_TEX_3D = 32,
    BINDING_TEX_CUBE = 64,
    BINDING_TEX_STACKED = 96,
    BINDING_SAMPLER = 128, // + SAMPLER_VARIANT_STRIDE * variant + fetch constant
    SAMPLER_VARIANT_STRIDE = 32,
};

// Samplers per fetch constant: the fetch constant / D3D sampler state, with the tfetch instruction's filter overrides
// applied (the combinations retail Halo 3 uses; others fall back to the nearest)
enum Sampler_Variant : u32 {
    Sampler_Fetch_Constant = 0,    // as the fetch constant says
    Sampler_Point = 1,             // mag = min = point (mip as the fetch constant)
    Sampler_Point_Mip_Point = 2,   // mag = min = mip = point, anisotropy off
    Sampler_Linear = 3,            // mag = min = linear
    Sampler_Linear_Mip_Linear = 4, // mag = min = mip = linear (and volume filters)
    Sampler_No_Aniso = 5,          // anisotropy off (fetch without a computed LOD, or AnisoFilter=disabled)
};

// XeSystem member indices (std140 offsets in the comment)
enum Sys : u32 {
    Sys_Ndc_Scale = 0, //  0 vec4: oPos.xyz *= scale; w = original mask pixels per guest pixel
    Sys_Ndc_Offset,    // 16 vec4: oPos.xyz += offset * oPos.w  (half-pixel offset in NDC; independent of host size)
    Sys_Pixel_Scale,   // 32 vec4: xy = guest pixels per host pixel (1/resolution scale), zw = guest window offset
    Sys_Alpha_Test,    // 48 uvec4: x = Xenos CompareFunction (7 always), y = alpha reference (float bits), z = flags (SYS_FLAG_*)
    Sys_Color_Exp_Bias, // 64 vec4: per render target colour multiplier (2^exp_bias); 1 for none
    Sys_Memexport,     // 80 uvec4[4]: {guest base dwords, size dwords, address lo, address hi}: an exported range; a stream
                       //    whose base (eA.x low 30 bits) falls inside writes at address + (base - entry base) * 4
    Sys_Point,         // 144 vec4: xy point size min/max (guest pixels), zw guest pixel -> NDC scale
    Sys_Vertex,        // 160 uvec4: x vertex index offset (int), y compute vertex base, z compute vertex count
    Sys_Tessellation,  // 176 vec4: xy adaptive edge factor range (VGT_HOS_MIN / MAX_TESS_LEVEL + 1), z factor endian (uint)
    Sys_Clip_Planes,   // 192 vec4[6]: user clip planes in clip space (PA_CL_UCP); zero when disabled (never clipped)
};
static const u32 SYS_SIZE = 288;
static const u32 SYS_CLIP_PLANES = 6;
static const u32 SYS_MEMBER_OFFSETS[10] = {0, 16, 32, 48, 64, 80, 144, 160, 176, 192};
static inline u32 sys_row(Sys member) { return SYS_MEMBER_OFFSETS[(u32)member] / 16; }

static const u32 SYS_FLAG_POINT_PRIMITIVE = 1; // a point list: param gen y negative, zw = the sprite coordinates (io.cpp)
static const u32 SYS_FLAG_ALPHA_TO_COVERAGE = 2;

// XeVertexFetch element flags (element[k].w): what the D3DDECLTYPE of the declaration element says, as the Xbox D3D
// runtime's bind-time patch writes it into the vfetch instruction (signedness, number format, signed RF mode, exp
// adjust), plus the declaration type's own component swizzle (GPUSWIZZLE x | y << 3 | z << 6 | w << 9: 0-3 a fetched
// component, 4 zero, 5 one), which the runtime folds into the instruction's destination swizzle (D3DCOLOR's ZYXW,
// FLOAT3's XYZ1). VF_HAS_SWIZZLE off: identity.
static const u32 VF_SIGNED = 1;
static const u32 VF_INTEGER = 2;
static const u32 VF_NO_ZERO = 4;
static const u32 VF_HAS_SWIZZLE = 8;
static const u32 VF_EXP_SHIFT = 8;
static const u32 VF_SWIZZLE_SHIFT = 16;

// XeVertexFetch.unpack[k] (version 5): element k's layout, which the device derives from its format and flags
// (xe_vertex_unpack_fill in xenos_spirv_abi.h), so the shader decodes every format with the same straight-line code
// instead of a switch over the formats at each vfetch.
//   x: component c's bit offset in its word (bits 0-4) and word index (bits 5-6), at bits 8c
//   y: component c's width in bits (0: the format lacks it, read as 0), at bits 8c
//   z: VF_MODE_* | VF_SIGNED / VF_INTEGER / VF_NO_ZERO as in the element flags (no zero only when signed)
//   w: the exp_adjust scale 2^exp as float bits (0 for an element nothing fills: reads zeros)
// XeVertexFetch.denominator[k]: per component the normalization divisor (2^w - 1, signed 2^(w-1) - 1), in float.
static const u32 VF_MODE_ZERO = 0;   // an unknown format: zeros
static const u32 VF_MODE_PACKED = 1; // fixed point, normalized or integer
static const u32 VF_MODE_HALF = 2;   // 16-bit floats
static const u32 VF_MODE_FLOAT = 3;  // 32-bit floats
static const u32 VF_MODE_SHIFT = 4;  // the mode at bits 4-5 of unpack.z

// XeFetch.derived[n] (version 5), from fetch constant n: x = the result components (bit c) a GPUSIGN_GAMMA channel
// feeds through the fetch constant's swizzle (degammaed), y = 2^exp_adjust as float bits.

// The binding contract's version: the shader pack (version 3) records it, and the device refuses a pack of another.
// 1: tmp/ucode_spirv's first contract (XeSystem 176 bytes); 2: XeSystem.tessellation and .clip_planes (288 bytes),
// declaration swizzles in XeVertexFetch element flags, adaptive tessellation helpers; 3: memexport ranges; 4: GPUSIGN_GAMMA
// fetches degammaed in the shader (the device keeps the raw codes in the image); 5: the device derives the degamma
// component mask and exp_adjust scale of each fetch constant (XeFetch.derived) and the layout of each vertex element
// (XeVertexFetch.unpack / .denominator); 7: version 5 with set 2's storage buffers for devices without device addresses.
static const u32 ABI_VERSION = 5;
static const u32 ABI_VERSION_BINDLESS = 6;
static const u32 ABI_VERSION_VIEWS = 7;

// ABI 7's set 2 (see the top)
static const u32 SET_MEMORY = 2;
static const u32 BINDING_STREAMS = 0;
static const u32 BINDING_EXPORTS = 1;
static const u32 MEMORY_STREAMS = 16;
static const u32 MEMORY_EXPORTS = 4;

// ABI 6 keeps the XeSystem, XeBoolLoop, XeFetch and XeVertexFetch UBOs. Each float bank
// is a table of 64 packed u16 chunk IDs, and each descriptor table is a list of u32 slots.
// The offsets in XePush are bytes from the same 64-byte-aligned arena base.
enum Push_Member : u32 {
    Push_Arena_BDA,
    Push_VS_Chunk_Table, Push_PS_Chunk_Table,
    Push_VS_Tex_Table, Push_PS_Tex_Table,
    Push_VS_Samp_Table, Push_PS_Samp_Table,
};
static const u32 PUSH_MEMBER_OFFSETS[7] = {0, 8, 12, 16, 20, 24, 28};
static const u32 BINDLESS_SAMPLER = 4; // image bindings are the TEX_* dimension indices (0..3)
static const u32 IMAGE_KEY_LIMIT = 4 * 32;
static const u32 SAMPLER_KEY_LIMIT = ((u32)Sampler_No_Aniso + 1) * 32;

// Wire records for container v3 / ABI 6. The packer fills the key slices in module order.
struct Module_Meta {
    u32 direct_float_mask[8];
    u16 relative_lo;
    u16 relative_hi_exclusive;
    u32 bool_mask[8];
    u32 loop_mask;
    u32 system_rows;
    u32 fetch_rows[3];
    u32 vertex_fetch_rows[4];
    u32 first_image_key;
    u32 first_sampler_key;
    u16 image_count;
    u16 sampler_count;
    u32 reserved_zero;
};
struct Entry_Overlay {
    u32 literal_row_mask[8];
};
static_assert(sizeof(Module_Meta) == 120, "Module_Meta is 120 bytes");
static_assert(sizeof(Entry_Overlay) == 32, "Entry_Overlay is 32 bytes");

// ---- Direct3D 12 (the HLSL backend, hlsl.cpp; shader pack version 4, shaderpack --dxil) ----
//
// The same contract, register = Vulkan binding and space = Vulkan set, so the D3D12 device fills the same blocks and
// tables as vulkan_device.cpp. One root signature (D3D12_ROOT_SIGNATURE, version 1.1, every stage, compute included)
// serves every module; each DXIL module embeds it (RTS0, which DXC checks the module's bindings against), and the pack
// carries it alone (rootsig_1_1) for CreateRootSignature:
//   root parameter 0-5  root CBV b0-b5 space0: XeSystem, XeFloatVS, XeFloatPS, XeBoolLoop, XeFetch, XeVertexFetch
//                       (the Vulkan set 0 bindings 0-5, same std140 = HLSL cbuffer layouts; ring slices by GPU VA)
//   root parameter 6    table SRV t0-t127 space1: Texture2D t(0 + n), Texture3D t(32 + n), TextureCube t(64 + n),
//                       Texture2DArray t(96 + n) of fetch constant n (Vulkan set 1 bindings 0-127)
//   root parameter 7    table Sampler s128-s319 space1: s(128 + 32 v + n), variant v of fetch constant n (set 1
//                       bindings 128-319; MipLODBias = the fetch constant LOD bias as Vulkan's mipLodBias)
//   root parameter 8    table SRV t0-t15 space2: ByteAddressBuffer per vertex stream (XeVertexFetch.stream[s]: x =
//                       the byte offset of vertex 0 in that view, y unused; z / w as Vulkan) — Vulkan's buffer device
//                       addresses, which D3D12 lacks
//   root parameter 9    table UAV u0-u3 space2: RWByteAddressBuffer per XeSystem.memexport entry (entry e writes u{e}
//                       at byte offset entry.z + dwords * 4; w unused)
// 16 DWORDs of the 64. Tables are DESCRIPTORS_VOLATILE (a shader reads only the descriptors it names: the device
// may leave the others unwritten); resource binding tier 2 (192 samplers in a table). No input layout: every vertex
// is fetched by the shader (SV_VertexID, which excludes BaseVertexLocation / StartVertexLocation where Vulkan's
// gl_VertexIndex includes them: the device adds them to XeSystem.vertex.x).
//
// Stage interface: D3D12 links stages by signature register, so every VS / DS output and PS input is one fixed
// struct (XeInterface, HLSL_INTERFACE, 32 registers): ABI locations 0-27 as float4 slots l0-l27 with their semantics
// (TEXCOORD0-15, COLOR0-3, POSITION0-3, NORMAL0-1, TANGENT0, BINORMAL0; unwritten slots are zero), the point sprite
// coordinates XESPRITETEXCOORD and the host point diameter XEPSIZE (one register), SV_Position, SV_ClipDistance0-1
// (the six user clip planes). Locations 28-31 (BLENDWEIGHT, BLENDINDICES, FOG, other) have no slot: no retail shader
// uses them, and the translator refuses one that would. D3D12 has no point sprites: a point list draws through the
// point GS helper (XeSystem.point.zw = the guest pixel -> NDC scale, 2 / the guest viewport size, which the D3D12
// device fills), which expands XEPSIZE into a quad with XESPRITETEXCOORD; points are front-facing as in Vulkan.
// Execution models: vertex vs_6_0, fragment ps_6_0, memexport-only vertex shaders cs_6_0 [numthreads(64, 1, 1)],
// the tessellated water ds_6_0 (domain tri; helpers: tess VS vs_6_0, tess HS hs_6_0 fractional_even / triangle_cw).
// Memexport UAVs u0-u3 are used by cs_6_0 modules and pixel shaders only: no vs_6_0 module declares one.
//
// For the D3D12 device (not checked by the pack build):
//   tessellated draws: the DS adds XeSystem.vertex.x to SV_PrimitiveID (the patch index, as the Vulkan TES adds it to
//     gl_PrimitiveID): it is the draw's patch offset there, never BaseVertexLocation;
//   front face: vulkan_backend.cpp's negative-height viewport gives Vulkan D3D's framebuffer orientation, so
//     FrontCounterClockwise = (front_face == VK_FRONT_FACE_COUNTER_CLOCKWISE) keeps SV_IsFrontFace = gl_FrontFacing;
//   sampler LOD bias: Vulkan's mipLodBias also biases explicit LODs (SampleLevel / OpImageSampleExplicitLod: vertex
//     fetches, fetches without computed LOD); D3D12's MipLODBias on SampleLevel is unverified (Xenia's D3D12 backend
//     sets MipLODBias = 0 and biases in the shader). If it differs, the fetch constant bias moves into the shader
//     (from XeFetch, both backends, an ABI bump);
//   derivatives: HLSL ddx / ddy (getGradients, the 3D layer gradients) compile to coarse derivatives in DXIL, where
//     SPIR-V OpDPdx / OpDPdy leave coarse or fine to the implementation;
//   fp32 denormals: shader model 6.0 leaves them to the driver (-denorm needs 6.2), as the SPIR-V does without
//     float-controls execution modes.
// HLSL min / max / clamp / saturate are IEEE minNum / maxNum (GLSL NMin / NMax / NClamp); where the SPIR-V uses
// FMin / FMax / FClamp (NaN undefined), the DXIL result is one of the results Vulkan allows.
#define XENOS_D3D12_ROOT_SIGNATURE \
    "RootFlags(0), " \
    "CBV(b0, space = 0), CBV(b1, space = 0), CBV(b2, space = 0), CBV(b3, space = 0), CBV(b4, space = 0), CBV(b5, space = 0), " \
    "DescriptorTable(SRV(t0, space = 1, numDescriptors = 128, flags = DESCRIPTORS_VOLATILE)), " \
    "DescriptorTable(Sampler(s128, space = 1, numDescriptors = 192, flags = DESCRIPTORS_VOLATILE)), " \
    "DescriptorTable(SRV(t0, space = 2, numDescriptors = 16, flags = DESCRIPTORS_VOLATILE)), " \
    "DescriptorTable(UAV(u0, space = 2, numDescriptors = 4, flags = DESCRIPTORS_VOLATILE | DATA_VOLATILE))"

static const u32 D3D12_ROOT_SYSTEM = 0; // root parameters 0-5: the CBVs of BINDING_SYSTEM .. BINDING_VERTEX_FETCH
static const u32 D3D12_ROOT_TEXTURES = 6;
static const u32 D3D12_ROOT_SAMPLERS = 7;
static const u32 D3D12_ROOT_VERTEX_STREAMS = 8;
static const u32 D3D12_ROOT_MEMEXPORT = 9;
static const u32 D3D12_SPACE_BUFFERS = 2; // vertex streams t0-t15, memexport u0-u3
static const u32 D3D12_VERTEX_STREAMS = 16;
static const u32 D3D12_MEMEXPORT_BUFFERS = 4;

// ---- the shader container (container.cpp) ----

enum Stage : u8 {
    Stage_Vertex = 0,
    Stage_Pixel = 1,
};

enum Decl_Usage : u32 {
    Usage_Position = 0,
    Usage_Blend_Weight = 1,
    Usage_Blend_Indices = 2,
    Usage_Normal = 3,
    Usage_PSize = 4,
    Usage_Texcoord = 5,
    Usage_Tangent = 6,
    Usage_Binormal = 7,
    Usage_Tess_Factor = 8,
    Usage_PositionT = 9,
    Usage_Color = 10,
    Usage_Fog = 11,
    Usage_Depth = 12,
    Usage_Sample = 13,
};
// the enum's name as Odin's %v printed it (Texcoord, Blend_Weight, ...); a value outside the enum prints as
// "%!(BAD ENUM VALUE=<n>)" there, as here
Str decl_usage_name(u32 usage);

struct Float_Def {
    u32 reg;      // stage-relative c#
    u32 value[4]; // float bits
};
struct Int_Def {
    u32 key;
    u32 value; // loop constant (count | start << 8 | step << 16)
};
struct Vertex_Element {
    u32 address; // vfetch instruction address (ALU/fetch slot index)
    u32 usage;   // Decl_Usage
    u32 index;
    u32 group;
};
struct Interpolator {
    u32 usage; // Decl_Usage
    u32 index;
    u32 reg;   // VS: o#, PS: r#
    u32 mask;
    u32 slot;  // VS only
};

struct Container {
    Stage stage;
    Array<u32> ucode; // host-order microcode dwords
    Array<Float_Def> float_defs;
    Array<Int_Def> int_defs;
    Array<Vertex_Element> vertex_elements;
    Array<Interpolator> interpolators;
    Array<u32> patch_addresses;
    u32 flags8;   // record +0x08
    u32 flags_c;
    u32 flags10;
    u32 reg_info; // record +0x14
    u32 ps_masks; // PS record +0x18
    u32 ps_flags; // PS record +0x1c
    u32 def_mask;
    u32 magic_flags; // container flags low byte: bit 0 vertex; others seen on memexport vertex shaders
};

enum Parse_Error {
    Parse_None,
    Parse_Bad_Magic,
    Parse_Bad_Size,
    Parse_Bad_Record,
    Parse_Bad_Defs,
};

Parse_Error container_parse(Slice<u8> object, Slice<u8> phys, Stage stage, Container *c);
void container_destroy(Container *c);

// ---- microcode (ucode.cpp) ----

enum Cf_Op : u8 {
    Cf_Nop = 0,
    Cf_Exec = 1,
    Cf_Exec_End = 2,
    Cf_Cond_Exec = 3,
    Cf_Cond_Exec_End = 4,
    Cf_Cond_Exec_Pred = 5,
    Cf_Cond_Exec_Pred_End = 6,
    Cf_Loop_Start = 7,
    Cf_Loop_End = 8,
    Cf_Cond_Call = 9,
    Cf_Return = 10,
    Cf_Cond_Jmp = 11,
    Cf_Alloc = 12,
    Cf_Cond_Exec_Pred_Clean = 13,
    Cf_Cond_Exec_Pred_Clean_End = 14,
    Cf_Mark_Vs_Fetch_Done = 15,
};
extern const char *const cf_op_names[16];

struct Cf {
    Cf_Op op;
    u32 w0, w1; // w1: 16 bits
    // exec family
    u32 address;
    u32 count;
    u32 sequence;
    bool is_yield;
    bool pred_clean;
    u32 bool_index;
    bool condition;
    // loop / call / jump
    u32 loop_id;
    bool is_repeat;
    bool pred_break;
    bool unconditional;
    bool predicated;
    // alloc
    u32 alloc_size;
    u32 alloc_type; // 1 position, 2 interpolators / colors, 3 memory
    u32 addr_mode;
};

bool cf_is_exec(Cf_Op op);
bool cf_ends_shader(Cf_Op op);
Cf cf_decode(u32 w0, u32 w1);
Array<Cf> cf_program(const Array<u32> &ucode);

enum Vec_Op : u8 {
    Vec_Add = 0, Vec_Mul, Vec_Max, Vec_Min, Vec_Seq, Vec_Sgt, Vec_Sge, Vec_Sne, Vec_Frc, Vec_Trunc, Vec_Floor, Vec_Mad,
    Vec_Cnd_Eq, Vec_Cnd_Ge, Vec_Cnd_Gt, Vec_Dp4, Vec_Dp3, Vec_Dp2_Add, Vec_Cube, Vec_Max4,
    Vec_Setp_Eq_Push, Vec_Setp_Ne_Push, Vec_Setp_Gt_Push, Vec_Setp_Ge_Push, Vec_Kill_Eq, Vec_Kill_Gt, Vec_Kill_Ge,
    Vec_Kill_Ne, Vec_Dst, Vec_Max_A, Vec_Op30, Vec_Op31,
};
extern const char *const vec_op_names[32];
extern const u8 vec_op_operands[32];

enum Sca_Op : u8 {
    Sca_Adds = 0, Sca_Adds_Prev, Sca_Muls, Sca_Muls_Prev, Sca_Muls_Prev2, Sca_Maxs, Sca_Mins, Sca_Seqs, Sca_Sgts, Sca_Sges,
    Sca_Snes, Sca_Frcs, Sca_Truncs, Sca_Floors, Sca_Exp, Sca_Logc, Sca_Log, Sca_Rcpc, Sca_Rcpf, Sca_Rcp,
    Sca_Rsqc, Sca_Rsqf, Sca_Rsq, Sca_Max_As, Sca_Max_Asf, Sca_Subs, Sca_Subs_Prev, Sca_Setp_Eq, Sca_Setp_Ne, Sca_Setp_Gt,
    Sca_Setp_Ge, Sca_Setp_Inv, Sca_Setp_Pop, Sca_Setp_Clr, Sca_Setp_Rstr,
    Sca_Kills_Eq, Sca_Kills_Gt, Sca_Kills_Ge, Sca_Kills_Ne, Sca_Kills_One, Sca_Sqrt, Sca_Op41, Sca_Mulsc0, Sca_Mulsc1,
    Sca_Addsc0, Sca_Addsc1, Sca_Subsc0, Sca_Subsc1, Sca_Sin, Sca_Cos, Sca_Retain_Prev,
    Sca_Op51, Sca_Op52, Sca_Op53, Sca_Op54, Sca_Op55, Sca_Op56, Sca_Op57, Sca_Op58, Sca_Op59, Sca_Op60, Sca_Op61,
    Sca_Op62, Sca_Op63,
};
extern const char *const sca_op_names[64];
// 0: none, 1: one operand (src3), 2: two-component single operand (a = W, b = X/Z), 3: c#.w and r#.x
extern const u8 sca_op_operands[64];

// export register numbers (alu vector_dest when export_data)
static const u32 EXPORT_VS_POSITION = 62;
static const u32 EXPORT_VS_POINT_SIZE = 63;
static const u32 EXPORT_PS_DEPTH = 61;
static const u32 EXPORT_ADDRESS = 32;
static const u32 EXPORT_DATA0 = 33;

struct Operand {
    bool is_temp;
    u32 reg;    // temp 0..63 / constant 0..255
    u32 rel;    // 0 absolute, 1 aL-relative, 2 a0-relative
    bool abs;
    bool negate;
    u8 swizzle[4]; // absolute components 0..3
};
static inline bool operand_eq(const Operand &a, const Operand &b) {
    return a.is_temp == b.is_temp && a.reg == b.reg && a.rel == b.rel && a.abs == b.abs && a.negate == b.negate &&
           memcmp(a.swizzle, b.swizzle, 4) == 0;
}
static inline bool swizzle_is_identity(const u8 s[4]) { return s[0] == 0 && s[1] == 1 && s[2] == 2 && s[3] == 3; }

struct Alu {
    u32 w[3];
    Vec_Op vec_op;
    Sca_Op sca_op;
    u32 vec_dest;
    bool vec_dest_rel;
    u32 sca_dest;
    bool sca_dest_rel;
    bool is_export;
    u32 vec_mask;
    u32 sca_mask;
    bool vec_clamp;
    bool sca_clamp;
    bool abs_constants;
    bool predicated;
    bool pred_condition;
    bool const_a0_rel;
    Operand vec_src[3];
    Operand sca_src[2];
    int sca_src_count;
};

Alu alu_decode(const u32 w[3]);
u32 alu_vec_result_mask(const Alu *a);
u32 alu_sca_result_mask(const Alu *a);
u32 alu_const0_mask(const Alu *a);
u32 alu_const1_mask(const Alu *a);

enum Fetch_Op : u8 {
    Fetch_Vertex_Fetch = 0,
    Fetch_Texture_Fetch = 1,
    Fetch_Get_Border_Frac = 16,
    Fetch_Get_Comp_Tex_Lod = 17,
    Fetch_Get_Gradients = 18,
    Fetch_Get_Weights = 19,
    Fetch_Set_Tex_Lod = 24,
    Fetch_Set_Grad_H = 25,
    Fetch_Set_Grad_V = 26,
};

struct Vertex_Fetch {
    u32 src_reg;
    bool src_rel;
    u32 src_swz; // 2 bits: component of the index
    u32 dst_reg;
    bool dst_rel;
    u32 dst_swz; // 12 bits, 3 per component: 0-3 xyzw, 4 zero, 5 one, 7 keep
    u32 const_index; // fetch constant 0..95
    u32 prefetch_count;
    bool is_signed;
    bool is_normalized; // num_format_all == 0
    u32 signed_rf_mode;
    bool index_rounded;
    u32 format;
    i32 exp_adjust;
    bool is_mini;
    bool predicated;
    bool pred_condition;
    u32 stride; // dwords
    i32 offset; // dwords
};

struct Texture_Fetch {
    Fetch_Op op;
    u32 src_reg;
    bool src_rel;
    u32 src_swz; // 6 bits, 2 per component (x, y, z)
    u32 dst_reg;
    bool dst_rel;
    u32 dst_swz;
    bool fetch_valid_only;
    u32 const_index; // 0..31
    bool unnormalized;
    u32 mag_filter, min_filter, mip_filter, aniso_filter;
    u32 vol_mag_filter, vol_min_filter;
    bool use_comp_lod;
    bool use_reg_lod;
    bool use_reg_gradients;
    u32 sample_location; // 0 centroid, 1 center
    i32 lod_bias;        // 1/16
    u32 dimension;       // 0 1D, 1 2D, 2 3D / stacked, 3 cube
    i32 offset_x, offset_y, offset_z; // 1/2
    bool predicated;
    bool pred_condition;
};

Fetch_Op fetch_op(const u32 w[3]);
Vertex_Fetch vfetch_decode(const u32 w[3]);
Texture_Fetch tfetch_decode(const u32 w[3]);
static inline u32 fetch_dst_component(u32 dst_swz, u32 i) { return (dst_swz >> (3 * i)) & 7; }
Str vertex_format_name(u32 f);
int vertex_format_components(u32 f);
int vertex_format_dwords(u32 f);

// ---- the decoded program (program.cpp) ----

enum Instr_Kind : u8 {
    Instr_Alu,
    Instr_Vfetch,
    Instr_Tfetch,
};

struct Instr {
    Instr_Kind kind;
    u32 address; // instruction slot (3 dwords)
    bool serialize;
    u32 w[3];
    Alu alu;
    Vertex_Fetch vf;
    Texture_Fetch tf;
    Vertex_Fetch vf_full; // the vfetch_full a vfetch_mini reuses (src, constant, stride)
};

// Binding of Cortana's raster-space mask and its affine VPOS transform in this permutation.
struct Guest_Grid {
    u32 sampler_mask;
    u32 xform;
};

struct Program {
    Guest_Grid guest_grid;
    Stage stage;
    Array<Cf> cf;
    Array<Instr> instrs;    // per exec in cf order
    Array<isize> exec_first; // cf index -> first instrs index (-1 for non-exec)
    Array<bool> labels;      // cf index is a jump / loop / call target
    bool has_labels;
    // facts
    int max_temp;  // highest temp register referenced (-1 none)
    bool temp_rel; // aL-relative temp addressing
    bool const_rel; // relative constant addressing
    bool uses_a0;
    bool uses_aL;
    bool uses_pred;
    bool kills;
    bool memexport;
    u64 exports; // bit per export register written (0..63)
    int vfetch_count;
    int tfetch_count;
    int max_float_const;
    u64 unfed_reads; // registers read before any write (straight-line approximation): inputs the hardware provides
    Str error;
};

bool program_build(Container *c, Program *p);
void program_destroy(Program *p);

// ---- the translations ----

enum Exec_Model : u8 {
    Model_Vertex = 0,
    Model_Tess_Eval = 2,
    Model_Fragment = 4,
    Model_Compute = 5,
};

struct Texture_Use {
    u32 fetch;
    u32 dim;     // TEX_*: 0 2D (1D/2D), 1 3D, 2 cube, 3 stacked (a tfetch3D records 1 and 3)
    u32 sampler; // 0 fetch constant, 1 point override, 2 linear override
};

struct Meta {
    Exec_Model model;
    int registers;
    bool labels;
    Array<Texture_Use> textures;
    int vertex_elements;
    u32 vs_outputs; // location mask
    u32 ps_inputs;
    int param_gen; // PS: register receiving VPOS/VFACE, -1 none
    u32 color_outputs;
    bool depth_output;
    bool kills;
    bool memexport;
    Array<u32> memexport_streams; // float constants holding the stream constants (mad eA, r, c_0100, c#)
    bool uses_bda;
    bool point_size;
    int float_defs;
    Array<Float_Def> defs; // the literal constants (def), which the device writes over the bound float constants
    Array<Vertex_Element> elements; // XeVertexFetch.element[k] = the vertex declaration element of this usage / index
    Module_Meta module_meta;
    Entry_Overlay overlay;
    Array<u32> image_keys;
    Array<u32> sampler_keys;
};

struct Result {
    Array<u32> words;
    Meta meta;
    Str error;
};

// host image kinds (binding bases above)
static const u32 TEX_2D = 0;
static const u32 TEX_3D = 1;
static const u32 TEX_CUBE = 2;
static const u32 TEX_STACKED = 3; // 2D array: a Xenos "3D" fetch constant whose data dimension is stacked 2D

static const float TEXEL_EPSILON = 1.5f / 1024; // Xenia shader.h kTextureCoordEpsilon

// The SPIR-V translation (translate.cpp).
Result translate(Container *c, Program *p, u32 abi = ABI_VERSION);
// One-call entry: the D3D shader object (+ container virtual part) and the physical microcode as stored in a tag.
Result translate_shader(Slice<u8> object, Slice<u8> physical, Stage stage, u32 abi = ABI_VERSION, Guest_Grid guest_grid = {});

// Shared by both backends.
Exec_Model exec_model(Container *c, Program *p);
Array<u32> loop_literal_ids(Program *p);
u32 register_count(Container *c, Program *p);
bool zero_rule(Slice<Float_Def> defs, const Operand *x, const Operand *y);
u32 sampler_variant(const Texture_Fetch *f);
bool param_gen_centred(Program *p, u32 pg);
bool instr_predicate(const Instr *in, bool *condition); // whether it has one; *condition: the p0 it runs on
bool instr_writes_predicate(const Instr *in);            // setp* (vector or scalar)
static inline u32 interface_location(u32 usage, u32 index) {
    switch (usage) {
    case Usage_Texcoord: return index & 15;
    case Usage_Color: return 16 + (index & 3);
    case Usage_Position: return 20 + (index & 3);
    case Usage_Normal: return 24 + (index & 1);
    case Usage_Tangent: return 26;
    case Usage_Binormal: return 27;
    case Usage_Blend_Weight: return 28;
    case Usage_Blend_Indices: return 29;
    case Usage_Fog: return 30;
    }
    return 31;
}

// The fixed host modules (helpers.cpp). version: the pack's SPIR-V version (SPIRV_VERSION_1_5 for ABI 7).
static const u32 SPIRV_VERSION_1_5 = 0x00010500;
static const u32 SPIRV_VERSION_1_6 = 0x00010600;
Array<u32> helper_tess_vs(Module_Meta *meta = nullptr, u32 version = SPIRV_VERSION_1_6);
Array<u32> helper_tess_tcs(u32 version = SPIRV_VERSION_1_6);
Array<u32> helper_rect_gs(u32 locations, u32 version = SPIRV_VERSION_1_6);
Array<u32> helper_rect_tess(u32 locations, u32 version = SPIRV_VERSION_1_6);

// The HLSL translation (hlsl.cpp). text: the whole module source; profile: the DXC target (vs_6_0 / ps_6_0 / cs_6_0 /
// ds_6_0).
struct HLSL_Result {
    Str text;
    Str profile;
    Meta meta;
    Str error;
};
HLSL_Result translate_hlsl(Container *c, Program *p);
HLSL_Result translate_shader_hlsl(Slice<u8> object, Slice<u8> physical, Stage stage, Guest_Grid guest_grid = {});
Str hlsl_root_signature();
Str hlsl_helper_tess_vs();
Str hlsl_helper_tess_hs();
bool hlsl_helper_rect_gs(u32 locations, Str *text, Str *err);
Str hlsl_helper_point_gs();

// ---- the structured control flow walker (helpers in program.cpp, used by both backends) ----
//
// Structured control flow for programs with labels. The Xenos control flow program jumps (cjmp) and loops
// (loop_start / loop_end) by cf index; the general translation runs it as Xenia does, in a `loop { switch (pc) }`
// dispatcher, which is correct for any program but leaves the driver's compiler an irreducible-looking state machine
// whose every case keeps every register live (the slowest modules of the pack to compile, by far). Halo 3's programs
// only use the shapes the shader compiler emits for structured HLSL, so most of them translate to nested SPIR-V
// selections and loops instead:
//
//   cjmp !c -> T  (forward, T inside the enclosing region)          if (!c) { [i+1, T) }
//   cjmp !c -> T  ... [T-1] jmp -> T2  (T2 > T)                      if (!c) { [i+1, T-1) } else { [T, T2) }
//   jmp -> T  with nothing else entering [i+1, T)                    [i+1, T) is unreachable: skipped
//   loop_start iN skip=e+1 / [e] loop_end iN body=s+1                the loop counter / aL push, then a SPIR-V loop
//                                                                    whose last block continues or breaks
//   exec_end (or a conditional one) with nothing executable after it: falls through to the end
//
// Each region must be single-entry: no jump from outside it lands inside (its first cf only through the construct).
// structure_walk checks a program once without emitting (emit = false); any other shape (a backward jump, a jump out
// of a loop, an end in the middle of the program, a call) keeps the dispatcher. Both translations run the same
// instructions in the same order with the same condition evaluations: only the branching between cf blocks differs.
//
// The walker is parametric in the translator state E (the SPIR-V T or the HLSL H), which has the fields `p` (the
// program) and `err`, and emits through the hooks E provides, one per construct. A hook that opens a construct returns
// what the matching hooks need to close it (Sw_Token: the SPIR-V merge / continue labels; HLSL needs nothing).
struct Sw_Token {
    u32 v[4];
};
bool structure_no_entry(Program *p, isize owner_lo, isize owner_hi, isize lo, isize hi, isize except = -1);
bool structure_tail_empty(Program *p, isize i);

template <typename E> bool structure_walk(E *t, isize a, isize b, bool emit) {
    Program *p = t->p;
    isize i = a;
    while (i < b) {
        Cf *cf = &p->cf[i];
        switch (cf->op) {
        case Cf_Cond_Jmp: {
            isize target = (isize)cf->address;
            if (target <= i || target > b) return false;
            if (cf->unconditional) {
                // [i+1, target) runs only if something jumps into it
                if (!structure_no_entry(p, i + 1, target - 1, i + 1, target)) return false;
                i = target;
                continue;
            }
            if (target == i + 1) {
                i += 1; // a jump to the next cf: nothing to skip (the condition has no side effects)
                continue;
            }
            // if / else: the taken branch (the else part) starts at target, and the fall-through part ends with an
            // unconditional jump over it
            Cf *last = &p->cf[target - 1];
            if (target - 1 > i && last->op == Cf_Cond_Jmp && last->unconditional && (isize)last->address > target &&
                (isize)last->address <= b) {
                isize join = (isize)last->address;
                // nothing but this jump enters the else part (its first cf included), nothing enters the then part
                if (!structure_no_entry(p, target, join - 1, target, join, i)) return false;
                if (!structure_no_entry(p, i + 1, target - 2, i + 1, target - 1)) return false;
                Sw_Token f = {};
                if (emit) f = t->sw_if_not_else_begin(cf);
                if (!structure_walk(t, i + 1, target - 1, emit)) return false;
                if (emit) t->sw_if_else_middle(f);
                if (!structure_walk(t, target, join, emit)) return false;
                if (emit) t->sw_if_else_end(f);
                i = join;
                continue;
            }
            if (!structure_no_entry(p, i + 1, target - 1, i + 1, target)) return false;
            Sw_Token f = {};
            if (emit) f = t->sw_if_not_begin(cf);
            if (!structure_walk(t, i + 1, target, emit)) return false;
            if (emit) t->sw_if_end(f);
            i = target;
            continue;
        }
        case Cf_Loop_Start: {
            // the matching loop_end (loops nest)
            isize e = -1;
            int depth = 0;
            for (isize k = i + 1; k < b; k++) {
                if (p->cf[k].op == Cf_Loop_Start) depth += 1;
                if (p->cf[k].op == Cf_Loop_End) {
                    if (depth == 0) {
                        e = k;
                        break;
                    }
                    depth -= 1;
                }
            }
            if (e < 0) return false;
            Cf *end = &p->cf[e];
            if (end->loop_id != cf->loop_id || (isize)end->address != i + 1 || (isize)cf->address != e + 1) return false;
            if (!structure_no_entry(p, i, e, i + 1, e + 1)) return false;
            Sw_Token f = {};
            if (emit) f = t->sw_loop_begin(cf);
            if (!structure_walk(t, i + 1, e, emit)) return false;
            if (emit) t->sw_loop_end(end, f);
            i = e + 1;
            continue;
        }
        case Cf_Loop_End: case Cf_Cond_Call: case Cf_Return:
            return false;
        default:
            break;
        }
        if (cf_is_exec(cf->op) && cf_ends_shader(cf->op) && !structure_tail_empty(p, i)) return false;
        if (emit) t->sw_emit_cf(cf, i);
        if (t->err.n != 0) return false;
        i += 1;
    }
    return true;
}

} // namespace xenos

#endif
