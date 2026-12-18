// shaderpack --dxbc: the shader pack for Direct3D 11. The version 4 pack's layout (dxil.cpp: the same translation,
// tables, keys and helpers) with module format 'DXBC': the HLSL of the Direct3D 12 pack rewritten for shader model
// 5.0 (dxbc_sm5) and compiled by d3dcompiler_47.dll's D3DCompile (Windows only, as the renderer). The Direct3D 11
// device (port/sdk/d3d/d3d11_backend.cpp) binds what each module's reflection (RDEF) names:
//   - textures and samplers compacted per module in their order of declaration, t0.. / s0.. (shader model 5.0 has 128
//     SRV slots but 16 samplers and no register spaces); the device maps each back to its slot of the universal layout
//     by name: xe_tf<fetch>_<2d|3d|cube|stacked> (t 0 / 32 / 64 / 96 + fetch) and xe_tf<fetch>_sampler<v> (s 128 +
//     32 v + fetch);
//   - Direct3D 11 views cannot swizzle: every fetch result goes through xe_swizzle(value, slot) with the slot's
//     swizzle from cbuffer XeSwizzle b6 (the device's, per stage: e_gpu_swizzle bytes, 0x06050403 the identity);
//   - the vertex streams t32-t47 (xe_stream_load: shader model 5.0 indexes resource arrays by literals only), the
//     memexport buffers u4-u7 (above the four render targets a pixel shader may write), the constant blocks b0-b5;
//   - fxc's limits: a negation statement as a sign flip (fxc folds `-x` into a select's source as a negate modifier,
//     which shader model 5.0 does not allow there: an internal compiler error), the dispatcher's `continue` out of a
//     switch as `break` + xe_pc (no continue in a switch), HLSL 2021's select / or as macros.
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

static const int DXBC_STREAM_BASE = 32;
static const int DXBC_MAX_TEXTURES = 32; // XeSwizzle's slots
static const int DXBC_MAX_SAMPLERS = 16;

// D3DCompile flags: IEEE strictness, optimization level 3, warnings are errors
static const u32 D3DCOMPILE_IEEE_STRICTNESS = 1u << 13;
static const u32 D3DCOMPILE_OPTIMIZATION_LEVEL3 = 1u << 15;
static const u32 D3DCOMPILE_WARNINGS_ARE_ERRORS = 1u << 18;
#if defined(_WIN32)
static const u32 DXBC_COMPILE_FLAGS = D3DCOMPILE_IEEE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS;
#else
static const u32 DXBC_COMPILE_FLAGS = 0;
#endif

static const char DXBC_PRELUDE[] =
    "#pragma warning(disable : 3557 3577 3595 4008 4714)\n"
    "#define select(c, a, b) ((c) ? (a) : (b))\n"
    "#define or(a, b) ((a) || (b))\n"
    "cbuffer XeSwizzle : register(b6) {\n"
    "\tuint4 xe_swizzles[8];\n"
    "};\n"
    "float xe_swizzle_pick(float4 v, uint c) {\n"
    "\treturn c == 3u ? v.x : (c == 4u ? v.y : (c == 5u ? v.z : (c == 6u ? v.w : (c == 2u ? 1.0 : 0.0))));\n"
    "}\n"
    "float4 xe_swizzle(float4 v, uint slot) {\n"
    "\tuint code = xe_swizzles[slot >> 2u][slot & 3u];\n"
    "\tfloat4 r = v;\n"
    "\t[branch] if (code != 0x06050403u) {\n"
    "\t\tr = float4(xe_swizzle_pick(v, code & 0xFFu), xe_swizzle_pick(v, (code >> 8u) & 0xFFu),\n"
    "\t\t\txe_swizzle_pick(v, (code >> 16u) & 0xFFu), xe_swizzle_pick(v, code >> 24u));\n"
    "\t}\n"
    "\treturn r;\n"
    "}\n";

static Str indent_of(Str l) {
    isize i = 0;
    while (i < l.n && (l.p[i] == '\t' || l.p[i] == ' ')) i += 1;
    return str_to(l, i);
}

// `t<digits>` with an optional .xyzw swizzle: the whole of s
static bool is_temp(Str s) {
    if (s.n < 2 || s.p[0] != 't') return false;
    isize i = 1;
    while (i < s.n && s.p[i] >= '0' && s.p[i] <= '9') i += 1;
    if (i == 1) return false;
    if (i == s.n) return true;
    if (s.p[i] != '.' || i + 1 == s.n) return false;
    for (isize k = i + 1; k < s.n; k++) {
        char c = s.p[k];
        if (c != 'x' && c != 'y' && c != 'z' && c != 'w') return false;
    }
    return true;
}

// the part of s before its first c (s must hold one, as Odin's slice by index_byte required)
static Str until_byte(Str s, char c) {
    isize k = str_index_byte(s, c);
    TOOL_CHECK(k >= 0, "slice out of range");
    return str_to(s, k);
}

// The Direct3D 12 module text in shader model 5.0 form (see the top); err when it cannot be (more textures or samplers
// than the device binds).
bool dxbc_sm5(Str text, Str *out, Str *err) {
    *out = {};
    *err = {};
    Array<Str> lines = str_split(text, "\n");
    Array<Str> res = {};
    res.reserve(lines.len + 64);
    Map<Str, isize> tex = {};
    int nsmp = 0;
    bool ok = true;
    for (Str line : lines) {
        Str trimmed = str_trim_space(line);
        if (str_has_prefix(line, "#define XE_ROOT_SIGNATURE") || str_eq(trimmed, "[RootSignature(XE_ROOT_SIGNATURE)]")) continue;
        if (str_contains(line, ", space0)")) line = str_replace_all(line, S(", space0)"), S(")"));
        // declarations
        if ((str_has_prefix(line, "Texture2D<float4> ") || str_has_prefix(line, "Texture3D<float4> ") ||
             str_has_prefix(line, "TextureCube<float4> ") || str_has_prefix(line, "Texture2DArray<float4> ")) &&
            str_has_suffix(line, ", space1);")) {
            isize sp = str_index_byte(line, ' ');
            Str rest = str_from(line, sp + 1);
            Str name = until_byte(rest, ' ');
            isize slot = tex.len();
            if (slot >= DXBC_MAX_TEXTURES) {
                *err = afmt("more than %d textures", DXBC_MAX_TEXTURES);
                ok = false;
                break;
            }
            tex.set(name, slot);
            line = tfmt("%s %s : register(t%d);", str_to(line, sp), name, slot);
        } else if (str_has_prefix(line, "SamplerState ") && str_has_suffix(line, ", space1);")) {
            Str rest = str_from(line, (isize)strlen("SamplerState "));
            Str name = until_byte(rest, ' ');
            if (nsmp >= DXBC_MAX_SAMPLERS) {
                *err = afmt("more than %d samplers", DXBC_MAX_SAMPLERS);
                ok = false;
                break;
            }
            line = tfmt("SamplerState %s : register(s%d);", name, nsmp);
            nsmp += 1;
        } else if (str_eq(line, "ByteAddressBuffer xe_vertex_streams[16] : register(t0, space2);")) {
            Buf sb = {};
            for (int s = 0; s < 16; s++) sb_fmt(&sb, "ByteAddressBuffer xe_vertex_stream%d : register(t%d);\n", s, DXBC_STREAM_BASE + s);
            sb.str("uint xe_stream_load(uint s, uint a) {\n\t[branch] switch (s) {\n");
            for (int s = 0; s < 15; s++) sb_fmt(&sb, "\tcase %du: return xe_vertex_stream%d.Load(a);\n", s, s);
            sb.str("\tdefault: return xe_vertex_stream15.Load(a);\n\t}\n}");
            line = str_temp_clone(sb.view());
            sb.b.free_all();
        } else if (str_eq(line, "RWByteAddressBuffer xe_memexport_buffers[4] : register(u0, space2);")) {
            line = S("RWByteAddressBuffer xe_memexport_buffers[4] : register(u4);");
        }
        // vertex stream loads: xe_vertex_streams[X].Load( -> xe_stream_load(X,
        for (;;) {
            isize k = str_index(line, "xe_vertex_streams[");
            if (k < 0) break;
            isize start = k + (isize)strlen("xe_vertex_streams[");
            isize close = str_index_byte(str_from(line, start), ']');
            if (close < 0 || !str_has_prefix(str_from(line, start + close), "].Load(")) {
                *err = S("a vertex stream access of another form");
                ok = false;
                break;
            }
            line = tfmt("%sxe_stream_load(%s, %s", str_to(line, k), str_sub(line, start, start + close),
                        str_from(line, start + close + (isize)strlen("].Load(")));
        }
        if (!ok) break;
        Str ind = indent_of(line);
        Str body = str_from(line, ind.n);
        // `T tN = -(E);` / `T tN = -tM;` -> a sign flip (no negate modifier for fxc to misplace)
        if (str_has_prefix(body, "float") && str_has_suffix(body, ";")) {
            isize eq = str_index(body, " = -");
            if (eq > 0) {
                Str decl = str_to(body, eq);
                Str rhs = str_sub(body, eq + (isize)strlen(" = -"), body.n - 1);
                Str operand = {};
                if (str_has_prefix(rhs, "(") && str_has_suffix(rhs, ")")) {
                    Str inner = str_sub(rhs, 1, rhs.n - 1);
                    int depth = 0;
                    bool balanced = true;
                    for (isize k = 0; k < inner.n; k++) {
                        if (inner.p[k] == '(') depth += 1;
                        if (inner.p[k] == ')') {
                            depth -= 1;
                            if (depth < 0) balanced = false;
                        }
                    }
                    if (balanced && depth == 0) operand = inner;
                } else if (is_temp(rhs)) {
                    operand = rhs;
                }
                Array<Str> parts = str_split(decl, " ");
                if (operand.n > 0 && parts.len == 2 && is_temp(parts[1])) {
                    line = tfmt("%s%s = asfloat(asuint(%s) ^ 0x80000000u);", ind, decl, operand);
                    body = str_from(line, ind.n);
                }
                parts.free_all();
            }
        }
        // `float4 tN = xe_tfF_K.SampleX(...);` -> through the slot's swizzle
        if (str_has_prefix(body, "float4 t") && str_has_suffix(body, ");")) {
            isize eq = str_index(body, " = xe_tf");
            if (eq > 0) {
                Str rhs = str_sub(body, eq + 3, body.n - 1);
                isize dot = str_index(rhs, ".Sample");
                if (dot > 0) {
                    if (isize *slot = tex.find(str_to(rhs, dot))) line = tfmt("%s%s = xe_swizzle(%s, %du);", ind, str_to(body, eq), rhs, *slot);
                }
            }
        }
        res.push(line);
    }
    lines.free_all();
    tex.free_all();
    if (!ok) {
        res.free_all();
        return false;
    }
    // the dispatcher: no continue in a switch
    for (isize i = 0; i < res.len; i++) {
        if (!str_eq(str_trim_space(res[i]), "switch (xe_pc) {")) continue;
        Str ind = indent_of(res[i]);
        Str close = tfmt("%s}", ind);
        isize j = i + 1;
        while (j < res.len && !str_eq(res[j], close)) {
            Str st = str_trim_space(res[j]);
            Str pre = indent_of(res[j]);
            if (str_eq(st, "continue;")) res[j] = tfmt("%sbreak;", pre);
            else if (str_eq(st, "break;")) res[j] = tfmt("%sxe_pc = -1; break;", pre);
            j += 1;
        }
        if (j + 1 >= res.len || !str_eq(res[j + 1], tfmt("%sbreak;", ind))) {
            res.free_all();
            *err = S("the dispatcher has another form");
            return false;
        }
        res[j + 1] = tfmt("%sif (xe_pc < 0) break;", ind);
        break;
    }
    Buf sb = {};
    sb.str(DXBC_PRELUDE);
    for (isize i = 0; i < res.len; i++) {
        sb.str(res[i]);
        if (i + 1 < res.len) sb.byte('\n');
    }
    res.free_all();
    *out = sb.view();
    return true;
}

// A DXIL profile (vs_6_0) as its shader model 5.0 one (vs_5_0).
Str dxbc_profile(Str profile) {
    if (str_has_suffix(profile, "_6_0")) return afmt("%s_5_0", str_to(profile, profile.n - 4));
    return profile;
}

// The DXBC container of a shader model 5.0 module: magic, size, a shader part (SHDR / SHEX) and its reflection (RDEF:
// the Direct3D 11 device binds by it).
Str dxbc_check_container(Slice<u8> c) {
    if (c.len < 32 || memcmp(c.data, "DXBC", 4) != 0) return S("not a DXBC container");
    if ((isize)le32_at(c.data + 24) != c.len) return S("container size mismatch");
    isize n = (isize)le32_at(c.data + 28);
    if (32 + 4 * n > c.len) return S("bad part table");
    bool shader = false, rdef = false;
    for (isize k = 0; k < n; k++) {
        isize o = (isize)le32_at(c.data + 32 + 4 * k);
        if (o + 8 > c.len) return S("bad part offset");
        const u8 *p = c.data + o;
        if (!memcmp(p, "SHDR", 4) || !memcmp(p, "SHEX", 4)) shader = true;
        else if (!memcmp(p, "RDEF", 4)) rdef = true;
    }
    if (!shader) return S("no shader part");
    if (!rdef) return S("no reflection part");
    return S("");
}

// ---- D3DCompile (d3dcompiler_47.dll: the fxc compiler; in System32 from Windows 8.1, else beside shaderpack.exe) ----

#if defined(_WIN32)
namespace {
struct ID3DBlob_Vtbl {
    HRESULT(WINAPI *QueryInterface)(void *self, const void *riid, void **out);
    ULONG(WINAPI *AddRef)(void *self);
    ULONG(WINAPI *Release)(void *self);
    void *(WINAPI *GetBufferPointer)(void *self);
    SIZE_T(WINAPI *GetBufferSize)(void *self);
};
struct ID3DBlob {
    ID3DBlob_Vtbl *vtbl;
};
typedef HRESULT(WINAPI *D3DCompile_Proc)(const void *src, SIZE_T size, const char *name, const void *defines, void *include,
                                         const char *entry, const char *target, UINT flags1, UINT flags2, ID3DBlob **code,
                                         ID3DBlob **errors);
INIT_ONCE g_dxbc_once = INIT_ONCE_STATIC_INIT;
D3DCompile_Proc g_dxbc_compile;
const char *g_dxbc_error;

BOOL CALLBACK dxbc_open(PINIT_ONCE, PVOID, PVOID *) {
    HMODULE lib = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!lib) {
        g_dxbc_error = "d3dcompiler_47.dll is not installed (it ships with Windows 8.1 and later; put it beside shaderpack.exe)";
        return TRUE;
    }
    FARPROC sym = GetProcAddress(lib, "D3DCompile");
    if (!sym) {
        g_dxbc_error = "d3dcompiler_47.dll has no D3DCompile";
        return TRUE;
    }
    g_dxbc_compile = (D3DCompile_Proc)(void *)sym;
    return TRUE;
}
} // namespace

// "" when the compiler can be used, else why not. D3DCompile is safe to call from several threads.
Str dxbc_compiler_error() {
    InitOnceExecuteOnce(&g_dxbc_once, dxbc_open, nullptr, nullptr);
    return g_dxbc_error ? S(g_dxbc_error) : S("");
}

// Compiles one module: its DXBC container (a heap buffer), or false and the compiler's diagnostics.
static bool dxbc_compile(Str text, Str profile, Str entry, Str name, Slice<u8> *code, Str *err) {
    *code = {};
    *err = dxbc_compiler_error();
    if (err->n > 0) return false;
    ID3DBlob *blob = nullptr, *errors = nullptr;
    HRESULT hr = g_dxbc_compile(text.p, (SIZE_T)text.n, str_cstr(name), nullptr, nullptr, str_cstr(entry), str_cstr(profile),
                                DXBC_COMPILE_FLAGS, 0, &blob, &errors);
    if (errors) {
        const char *p = (const char *)errors->vtbl->GetBufferPointer(errors);
        isize n = (isize)errors->vtbl->GetBufferSize(errors);
        if (hr < 0 || !blob) *err = str_clone(Str{p, tmin<isize>(n, 600)});
        errors->vtbl->Release(errors);
    }
    if (hr < 0 || !blob) {
        if (blob) blob->vtbl->Release(blob);
        if (err->n == 0) *err = afmt("D3DCompile failed: %08x", (u32)hr);
        return false;
    }
    const u8 *p = (const u8 *)blob->vtbl->GetBufferPointer(blob);
    isize n = (isize)blob->vtbl->GetBufferSize(blob);
    u8 *copy = (u8 *)mem_alloc(n ? (size_t)n : 1);
    memcpy(copy, p, (size_t)n);
    blob->vtbl->Release(blob);
    *code = Slice<u8>{copy, n};
    return true;
}
#else
// the Direct3D 11 pack is built on Windows only (d3dcompiler_47.dll)
Str dxbc_compiler_error() { return S("the Direct3D 11 shader pack is built on Windows only (d3dcompiler_47.dll)"); }

static bool dxbc_compile(Str, Str, Str, Str, Slice<u8> *code, Str *err) {
    *code = {};
    *err = dxbc_compiler_error();
    return false;
}
#endif

// One module of the pool (dxil_compile_module for --dxbc): the text in shader model 5.0 form, compiled by D3DCompile,
// cached by the compiler, its flags, the profile and the text (as --dxil caches by DXC's version).
void dxbc_compile_module(Dxil_Compile_Pool *pool, isize i) {
    Dxil_Module *m = &pool->modules[i];
    Str text, cerr;
    if (!dxbc_sm5(m->text, &text, &cerr)) {
        m->error = afmt("shader model 5.0: %s", cerr);
        return;
    }
    Str profile = dxbc_profile(m->profile);
    Buf key_text = {};
    key_text.str(pool->dxc_version);
    key_text.byte(0);
    sb_fmt(&key_text, "%08x", DXBC_COMPILE_FLAGS);
    key_text.byte(0);
    key_text.str(profile);
    key_text.byte(0);
    key_text.str(m->entry);
    key_text.byte(0);
    key_text.str(text);
    Xxh128 h = xxh3_128(key_text.b.data, (size_t)key_text.b.len);
    key_text.b.free_all();
    Str cache_path = tfmt("%s/cache/%016x%016x.dxbc", pool->work, h.hi, h.lo);
    Str src = tfmt("%s/hlsl/%d.hlsl", pool->work, i);
    Str out = tfmt("%s/dxil/%d.dxbc", pool->work, i);
    write_file(src, text);
    if (!opts.rebuild) {
        Array<u8> data;
        if (read_entire_file(cache_path, &data)) {
            m->code = data.slice();
            m->cached = true;
            free((void *)text.p);
            return;
        }
    }
    Slice<u8> code;
    Str err;
    bool ok = dxbc_compile(text, profile, m->entry, src, &code, &err);
    free((void *)text.p);
    if (!ok) {
        m->error = err;
        return;
    }
    m->code = code;
    write_entire_file(out, code.data, code.len);
    write_entire_file(cache_path, code.data, code.len);
}
