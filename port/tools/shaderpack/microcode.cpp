// The retail Xenos shaders, by microcode: every compiled shader the game can bind, with the Xbox constant table the
// tag stores beside it and what the tags say it implements. The pack builders (xenos.cpp, dxil.cpp) translate each
// one and key it by (stage, FNV-1a 64 of the microcode), the key the PC D3D device resolves a retail D3DVertexShader /
// D3DPixelShader (or a CreateVertexShader / CreatePixelShader function) by.
//
// Where the game's shaders come from (tu/graphicslibxbox/render_method_submit.cpp, rasterizer_main.cpp):
//   - explicit shaders: rasterizer_globals ('rasg') explicit slot -> vtsh + pixl tags;
//   - render methods: the render_method_definition ('rmdf') shared vertex shader ('glvs', +0x44) by vertex type and
//     entry point, and its shared pixel shader ('glps', +0x34) by entry point (shader index, or per option of one
//     category); an entry of -1 falls back to the template's ('rmt2') own vtsh (+0x00) / pixl (+0x10).
//
// Layouts (include/rasterizer/rasterizer_shader_definitions.h, rasterizer_shader_tag_types.h,
// rasterizer_compiled_shader_types.h, render_methods/render_method_shader_definition_types.h; checked against every
// retail map):
//   vtsh / pixl (0x20): flags, entry point block +0x04, version +0x10, compiled shader block +0x14
//     pixl entry point element: (start, count) bytes, indexed by e_entry_point
//     vtsh entry point element (0xc): a block of (start, count) bytes indexed by e_vertex_type
//   glvs (0x1c): vertex type block +0x00 (elements: a block of entry points), compiled shader block +0x10
//   glps (0x1c): entry point block +0x00, compiled shader block +0x10
//     entry point (0x10): category dependency block +0x00 (0x10: category +0, block of int32 shader index per
//     option +4), shader index +0x0c
//   compiled shader (0x50): Xbox constant table block at +0x28 (8-byte elements: string id name, u16 register,
//     u8 register count, u8 D3DXREGISTER_SET), the D3D shader object pointer at +0x4c.
//   D3D shader object (Xenos, big-endian; port_cache_swap_tags leaves it so): D3DResource header with the physical
//     microcode pointer in Identifier (+0x10, what XGRegister*Shader receives); the microcode container (magic
//     0x102a11xx, virtual size, physical size) right after the object: +0x28 for D3DPixelShader, +0x368 for
//     D3DVertexShader (its bind state).
// The microcode hashed is the physical part: the Xenos instruction words, byte for byte as on the Xbox (big-endian).
// A CreateVertexShader / CreatePixelShader function is the container (virtual part) followed by the physical part.
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

static Slice<u8> sub(const Array<u8> &b, isize at, isize n) {
    TOOL_CHECK(at >= 0 && n >= 0 && at + n <= b.len, "slice out of range");
    return Slice<u8>{b.data + at, n};
}
static Array<u8> clone_bytes(Slice<u8> s) {
    Array<u8> a = {};
    a.append(s);
    return a;
}

// Resolve the authored mask binding from each compiled permutation's Xbox constant table.
xenos::Guest_Grid guest_grid(Microcode_Shader *s) {
    if (s->stage != PS) return {};
    for (Microcode_Source &src : s->sources) {
        if (!str_has_prefix(src.name, "shaders\\cortana_templates\\")) continue;
        xenos::Guest_Grid grid = {};
        bool has_xform = false;
        for (Xbox_Constant &c : src.constants) {
            if (c.set == REGSET_SAMPLER && str_eq(c.name, "scanline_map") && c.reg < 32) grid.sampler_mask = 1u << c.reg;
            if (c.set == REGSET_FLOAT4 && str_eq(c.name, "scanline_map_xform") && c.reg < 256) {
                grid.xform = (u32)c.reg;
                has_xform = true;
            }
        }
        if (grid.sampler_mask != 0 && has_xform) return grid;
    }
    return {};
}

static u64 microcode_key(u64 h, Pack_Stage stage) { return h ^ ((u64)stage + 1) * 0x9e3779b97f4a7c15ull; }

// The semantics a microcode container declares: a vertex shader's vertex elements and interpolators, a pixel shader's
// interpolators (the words port/tools/xenos_spirv container_parse reads), as FNV-1a 64 over their big-endian bytes; 0
// when the container's record does not fit. The translation binds inputs and outputs by them, and the same microcode
// can declare different ones: Title Update 2's shared vertex shader 8 is vertex shader 1's microcode with its second
// interpolator Texcoord1 instead of Color0. The runtime computes the same (null_device.cpp shader_semantics).
static u64 microcode_semantics(Slice<u8> c, Pack_Stage stage) {
    if (c.len < 0x24) return 0;
    isize vsize = (isize)be32(c, 4);
    isize so = (isize)be32(c, 0x18);
    if (vsize > c.len || vsize % 4 != 0 || so % 4 != 0 || so < 0x24 || so + 0x24 > vsize) return 0;
    isize at = so + 0x20, end = vsize;
    if (stage == VS) {
        u64 nint = (u64)((be32(c, so + 8) >> 20) & 0xf) + 1;
        u64 nve = (u64)be32(c, so + 0x1c), npatch = (u64)be32(c, so + 0x20);
        u64 base = (u64)(so + 0x24) + 4 * (u64)be32(c, so + 0x18);
        if (base + 4 * (nve + nint + npatch) > (u64)vsize) nint = 0;
        if (base > (u64)vsize) return 0;
        at = (isize)base;
        end = (isize)tmin<u64>(base + 4 * (nve + nint), (u64)vsize);
    }
    TOOL_CHECK(at <= end, "slice out of range");
    return fnv64a(c.data + at, (size_t)(end - at));
}

// The shader with this microcode and these semantics, and the hash the pack keys it by: the first one seen keeps the
// microcode's own hash, a later one that declares other semantics is kept apart under hash ~ semantics (the runtime
// looks for that first).
static bool microcode_find(Microcode_Set *set, u64 h, u64 semantics, Pack_Stage stage, u64 *key_hash, isize *index) {
    isize *i = set->index.find(microcode_key(h, stage));
    if (!i) {
        *key_hash = h;
        *index = 0;
        return false;
    }
    if (semantics == 0 || set->shaders[*i].semantics == semantics) {
        *key_hash = h;
        *index = *i;
        return true;
    }
    u64 v = h ^ semantics;
    isize *j = set->index.find(microcode_key(v, stage));
    *key_hash = v;
    *index = j ? *j : 0;
    return j != nullptr;
}

// microcode and constants of the compiled shader element at tag-space address `element`
static bool microcode_read_compiled(Map_File *m, Microcode_Set *set, u32 element, Pack_Stage stage, const Microcode_Source &src) {
    isize e;
    if (!map_at(m, element, 0x50, &e)) return false;
    Array<u8> &b = m->b;
    u32 rtp = be32(b, e + 0x4c);
    if (rtp == 0) return true; // no D3D object: nothing the game could bind
    isize ch = stage == PS ? 0x28 : 0x368;
    isize rt;
    if (!map_at(m, rtp, ch + 12, &rt)) return false;
    if ((be32(b, rt + ch) & 0xffffff00) != 0x102a1100) {
        errfln("shaderpack: %s: shader object %x has no microcode container at +%x", m->path, rtp, ch);
        set->errors += 1;
        return false;
    }
    isize psize = (isize)be32(b, rt + ch + 8);
    if (psize <= 0 || psize % 4 != 0) {
        errfln("shaderpack: %s: shader object %x: physical size %d", m->path, rtp, psize);
        set->errors += 1;
        return false;
    }
    isize phys;
    if (!map_at(m, be32(b, rt + 0x10), psize, &phys)) return false;
    Microcode_Source s = src;
    s.constants = {};
    isize nc = (isize)be32(b, e + 0x28);
    u32 cp = be32(b, e + 0x2c);
    for (isize c = 0; c < nc; c++) {
        isize k;
        if (!map_at(m, cp + (u32)(8 * c), 8, &k)) return false;
        Xbox_Constant xc;
        xc.name = map_sid(m, be32(b, k));
        xc.reg = (u16)be16(b, k + 4);
        xc.count = b[k + 6];
        xc.set = b[k + 7];
        s.constants.push(xc);
    }
    isize vsize = (isize)be32(b, rt + ch + 4);
    isize obj;
    if (!map_at(m, rtp, ch + vsize, &obj)) return false;
    u64 semantics = microcode_semantics(sub(b, obj + ch, vsize), stage);
    Slice<u8> code = sub(b, phys, psize);
    u64 h;
    isize i;
    if (!microcode_find(set, fnv64a(code.data, (size_t)code.len), semantics, stage, &h, &i)) {
        i = set->shaders.len;
        set->index.set(microcode_key(h, stage), i);
        Microcode_Shader sh = {};
        sh.hash = h;
        sh.size = psize;
        sh.stage = stage;
        sh.semantics = semantics;
        if (set->keep_code) {
            sh.object = clone_bytes(sub(b, obj, ch + vsize));
            sh.ucode = clone_bytes(code);
        }
        set->shaders.push(sh);
    }
    // one source per distinct attribution (the same tag is read from every map that has it)
    for (Microcode_Source &o : set->shaders[i].sources) {
        if (o.kind == s.kind && str_eq(o.name, s.name) && o.explicit_slot == s.explicit_slot && o.ep == s.ep && o.vt == s.vt &&
            o.category == s.category && o.option == s.option)
            return true;
    }
    s.name = str_clone(s.name);
    set->shaders[i].sources.push(s);
    return true;
}

static int microcode_read_executable_image(Array<u8> &b, Microcode_Set *set) {
    int found = 0;
    isize n = b.len;
    for (isize at = 0; at + 0x28 <= n; at += 4) {
        u32 magic = be32(b, at);
        if ((magic & 0xffffff00) != 0x102a1100 || (magic & 0xff) > 1) continue;
        Pack_Stage stage = (magic & 0xff) == 1 ? VS : PS;
        isize vsize = (isize)be32(b, at + 4), psize = (isize)be32(b, at + 8);
        if (vsize < 0x28 || vsize % 4 != 0 || vsize > 0x10000 || psize <= 0 || psize % 4 != 0 || psize > 0x10000 ||
            at + vsize + psize > n)
            continue;
        isize ct_size_at = (isize)be32(b, at + 0x10);
        if (ct_size_at < 0x14 || ct_size_at + 4 + 0x1c > vsize) continue;
        isize ct = at + ct_size_at + 4;
        isize ct_size = (isize)be32(b, ct - 4);
        u32 version = be32(b, ct + 8);
        if (be32(b, ct) != 0x1c || ct_size < 0x1c || ct_size_at + 4 + ct_size > vsize ||
            version >> 16 != (stage == VS ? 0xfffeu : 0xffffu))
            continue;
        isize count = (isize)be32(b, ct + 12), info = (isize)be32(b, ct + 16);
        if (count < 0 || count > 256 || (count > 0 && (info < 0x1c || info + 20 * count > ct_size))) continue;
        Microcode_Source src = {};
        src.kind = Kind_Function;
        src.explicit_slot = -1;
        src.ep = -1;
        src.vt = -1;
        src.category = -1;
        src.option = -1;
        bool good = true;
        for (isize c = 0; c < count; c++) {
            isize k = ct + info + 20 * c;
            isize name_at = (isize)be32(b, k);
            if (name_at <= 0 || name_at >= ct_size) {
                good = false;
                break;
            }
            isize end = ct + name_at;
            while (end < ct + ct_size && b[end] != 0) end += 1;
            if (end >= ct + ct_size) {
                good = false;
                break;
            }
            Xbox_Constant xc;
            xc.name = str_clone(Str{(const char *)b.data + ct + name_at, end - (ct + name_at)});
            xc.reg = (u16)be16(b, k + 6);
            xc.count = (u8)be16(b, k + 8);
            xc.set = (u8)be16(b, k + 4);
            src.constants.push(xc);
        }
        if (!good) {
            src.constants.free_all();
            continue;
        }
        Slice<u8> phys = sub(b, at + vsize, psize);
        u64 semantics = microcode_semantics(sub(b, at, vsize), stage);
        u64 h;
        isize seen_index;
        if (microcode_find(set, fnv64a(phys.data, (size_t)phys.len), semantics, stage, &h, &seen_index)) {
            src.constants.free_all(); // the same shader is already known (a tag, or an earlier copy in the image)
            continue;
        }
        src.name = afmt("executable+0x%x", at);
        set->index.set(microcode_key(h, stage), set->shaders.len);
        Microcode_Shader sh = {};
        sh.hash = h;
        sh.size = psize;
        sh.stage = stage;
        sh.semantics = semantics;
        if (set->keep_code) {
            // a function is the container alone: the translator reads it after an (absent, zeroed) shader object
            isize ch = stage == PS ? 0x28 : 0x368;
            sh.object.resize(ch + vsize);
            memcpy(sh.object.data + ch, b.data + at, (size_t)vsize);
            sh.ucode = clone_bytes(phys);
        }
        sh.sources.push(src);
        set->shaders.push(sh);
        found += 1;
        at += vsize + psize - 4;
    }
    return found;
}

// The D3D shader functions an executable image embeds (--executable: the retail PE, whose data is big-endian): every
// microcode container in it, found by its magic and accepted when its sizes fit and its D3DX constant table parses.
// Container (big-endian words): magic 0x102a1100 | stage (0 pixel, 1 vertex), virtual size, physical size, ..,
// +0x10 the offset of the constant table's size word; the D3DXSHADER_CONSTANTTABLE follows that word (Size 0x1c,
// Creator, Version 0xfffe/0xffff...., Constants, ConstantInfo, Flags, Target; offsets from the table) with 20-byte
// D3DXSHADER_CONSTANTINFO records (Name, RegisterSet u16, RegisterIndex u16, RegisterCount u16, ..). The physical
// microcode follows the virtual part.
bool microcode_read_executable(Str path, Microcode_Set *set, int *found) {
    Array<u8> data;
    *found = 0;
    if (!read_entire_file(path, &data)) {
        errfln("shaderpack: cannot read %s", path);
        return false;
    }
    *found = microcode_read_executable_image(data, set);
    data.free_all();
    return true;
}

// The PC game itself (halo3.exe) keeps the shared shaders Title Update 2 added to the executable (rasterizer_main.cpp
// k_rasterizer_*_shader_8/9) as arrays of 32-bit words in its own, little-endian, byte order. The retail PE a player
// unpacks from a disc predates them, so the pack reads them from the game: the image with every word byte-swapped is
// read like a retail PE (functions already known from the retail PE or the maps are skipped).
bool microcode_read_game_executable(Str path, Microcode_Set *set, int *found) {
    Array<u8> data;
    *found = 0;
    if (!read_entire_file(path, &data)) {
        errfln("shaderpack: cannot read %s", path);
        return false;
    }
    for (isize i = 0; i + 4 <= data.len; i += 4) {
        tswap(data.data[i], data.data[i + 3]);
        tswap(data.data[i + 1], data.data[i + 2]);
    }
    *found = microcode_read_executable_image(data, set);
    data.free_all();
    return true;
}

// compiled shader block of a vtsh / pixl (at +0x14) or glvs / glps (at +0x10): (count, address)
static bool microcode_shader_block(Map_File *m, u32 addr, isize at, isize *count, u32 *block) {
    isize base;
    if (!map_at(m, addr, at + 0xc, &base)) return false;
    *count = (isize)be32(m->b, base + at);
    *block = be32(m->b, base + at + 4);
    return true;
}

static bool microcode_read_pixl(Map_File *m, Microcode_Set *set, isize t, const Microcode_Source &src) {
    Tag_Group g;
    u32 addr;
    if (!map_tag_group(m, t, &g, &addr)) return false;
    if (!group_is(g, "pixl")) return false;
    isize base, count;
    u32 blk;
    if (!map_at(m, addr, 0x20, &base)) return false;
    if (!microcode_shader_block(m, addr, 0x14, &count, &blk)) return false;
    isize ne = (isize)be32(m->b, base + 4);
    u32 eb = be32(m->b, base + 8);
    for (isize e = 0; e < ne; e++) {
        isize k;
        if (!map_at(m, eb + (u32)(2 * e), 2, &k)) return false;
        isize start = m->b[k], n = m->b[k + 1];
        for (isize p = 0; p < n; p++) {
            if (start + p >= count) {
                set->errors += 1;
                continue;
            }
            Microcode_Source s = src;
            s.ep = e;
            microcode_read_compiled(m, set, blk + (u32)(0x50 * (start + p)), PS, s);
        }
    }
    return true;
}

static bool microcode_read_vtsh(Map_File *m, Microcode_Set *set, isize t, const Microcode_Source &src) {
    Tag_Group g;
    u32 addr;
    if (!map_tag_group(m, t, &g, &addr)) return false;
    if (!group_is(g, "vtsh")) return false;
    isize base, count;
    u32 blk;
    if (!map_at(m, addr, 0x20, &base)) return false;
    if (!microcode_shader_block(m, addr, 0x14, &count, &blk)) return false;
    isize ne = (isize)be32(m->b, base + 4);
    u32 eb = be32(m->b, base + 8);
    for (isize e = 0; e < ne; e++) {
        isize ee;
        if (!map_at(m, eb + (u32)(0xc * e), 0xc, &ee)) return false;
        isize nv = (isize)be32(m->b, ee);
        u32 vb = be32(m->b, ee + 4);
        for (isize v = 0; v < nv; v++) {
            isize k;
            if (!map_at(m, vb + (u32)(2 * v), 2, &k)) return false;
            isize start = m->b[k], n = m->b[k + 1];
            for (isize p = 0; p < n; p++) {
                if (start + p >= count) {
                    set->errors += 1;
                    continue;
                }
                Microcode_Source s = src;
                s.ep = e;
                s.vt = v;
                microcode_read_compiled(m, set, blk + (u32)(0x50 * (start + p)), VS, s);
            }
        }
    }
    return true;
}

// one glvs / glps entry point element (0x10) at file offset o: the compiled shader it selects (or per option)
static bool microcode_read_global_entry(Map_File *m, Microcode_Set *set, isize o, isize count, u32 blk, Pack_Stage stage,
                                        const Microcode_Source &src) {
    isize nd = (isize)be32(m->b, o);
    u32 dp = be32(m->b, o + 4);
    if (nd > 0) {
        isize d;
        if (!map_at(m, dp, 0x10, &d)) return false;
        isize cat = (isize)be32(m->b, d);
        isize no = (isize)be32(m->b, d + 4);
        u32 op = be32(m->b, d + 8);
        for (isize opt = 0; opt < no; opt++) {
            isize k;
            if (!map_at(m, op + (u32)(4 * opt), 4, &k)) return false;
            isize idx = (isize)(i32)be32(m->b, k);
            if (idx < 0) continue;
            if (idx >= count) {
                set->errors += 1;
                continue;
            }
            Microcode_Source s = src;
            s.category = cat;
            s.option = opt;
            microcode_read_compiled(m, set, blk + (u32)(0x50 * idx), stage, s);
        }
        return true;
    }
    isize idx = (isize)(i32)be32(m->b, o + 0xc);
    if (idx < 0) return true;
    if (idx >= count) {
        set->errors += 1;
        return true;
    }
    microcode_read_compiled(m, set, blk + (u32)(0x50 * idx), stage, src);
    return true;
}

static Microcode_Source make_source(Microcode_Kind kind, Str name, isize explicit_slot) {
    Microcode_Source s = {};
    s.kind = kind;
    s.name = name;
    s.explicit_slot = explicit_slot;
    s.ep = -1;
    s.vt = -1;
    s.category = -1;
    s.option = -1;
    return s;
}

// the shared shaders of a render method definition (rmdf +0x34 glps, +0x44 glvs)
static bool microcode_read_rmdf(Map_File *m, Microcode_Set *set, Str name, u32 addr) {
    isize base;
    if (!map_at(m, addr, 0x54, &base)) return false;
    Microcode_Source src = make_source(Kind_Shared, name, -1);
    isize glps = map_tag_ref(m, base + 0x34);
    if (glps >= 0) {
        Tag_Group g;
        u32 gaddr;
        if (!map_tag_group(m, glps, &g, &gaddr)) return false;
        if (!group_is(g, "glps")) return false;
        isize gb, count;
        u32 blk;
        if (!map_at(m, gaddr, 0x1c, &gb)) return false;
        if (!microcode_shader_block(m, gaddr, 0x10, &count, &blk)) return false;
        isize ne = (isize)be32(m->b, gb);
        u32 ep = be32(m->b, gb + 4);
        for (isize e = 0; e < ne; e++) {
            isize o;
            if (!map_at(m, ep + (u32)(0x10 * e), 0x10, &o)) return false;
            Microcode_Source s = src;
            s.ep = e;
            if (!microcode_read_global_entry(m, set, o, count, blk, PS, s)) return false;
        }
    }
    isize glvs = map_tag_ref(m, base + 0x44);
    if (glvs >= 0) {
        Tag_Group g;
        u32 gaddr;
        if (!map_tag_group(m, glvs, &g, &gaddr)) return false;
        if (!group_is(g, "glvs")) return false;
        isize gb, count;
        u32 blk;
        if (!map_at(m, gaddr, 0x1c, &gb)) return false;
        if (!microcode_shader_block(m, gaddr, 0x10, &count, &blk)) return false;
        isize nv = (isize)be32(m->b, gb);
        u32 vp = be32(m->b, gb + 4);
        for (isize v = 0; v < nv; v++) {
            isize vo;
            if (!map_at(m, vp + (u32)(0xc * v), 0xc, &vo)) return false;
            isize ne = (isize)be32(m->b, vo);
            u32 ep = be32(m->b, vo + 4);
            for (isize e = 0; e < ne; e++) {
                isize o;
                if (!map_at(m, ep + (u32)(0x10 * e), 0x10, &o)) return false;
                Microcode_Source s = src;
                s.ep = e;
                s.vt = v;
                if (!microcode_read_global_entry(m, set, o, count, blk, VS, s)) return false;
            }
        }
    }
    return true;
}

// the retail shaders of one map
bool map_read_microcode(Map_File *m, Microcode_Set *set) {
    // the vertex / pixel shader tags the rasterizer_globals slots reference; the others named rasterizer\shaders\<name>
    // (the HUD's chud_*) are explicit shaders known by name only (explicit -1)
    Map<isize, bool> in_rasg = {};
    bool ok = true;
    for (isize t = 0; t < m->ntags && ok; t++) {
        Tag_Group g;
        u32 addr;
        if (!map_tag_group(m, t, &g, &addr) || !group_is(g, "rasg")) continue;
        isize base;
        if (!map_at(m, addr, 0xa4, &base)) {
            ok = false;
            break;
        }
        isize count = (isize)be32(m->b, base + 0x38);
        u32 ptr = be32(m->b, base + 0x3c);
        for (isize i = 0; i < count; i++) {
            isize e;
            if (!map_at(m, ptr + (u32)(0x20 * i), 0x20, &e)) {
                ok = false;
                break;
            }
            isize vs = map_tag_ref(m, e);
            if (vs >= 0) in_rasg.set(vs, true);
            isize ps = map_tag_ref(m, e + 0x10);
            if (ps >= 0) in_rasg.set(ps, true);
        }
    }
    for (isize t = 0; t < m->ntags && ok; t++) {
        Tag_Group g;
        u32 addr;
        if (!map_tag_group(m, t, &g, &addr) || in_rasg.has(t) || !(group_is(g, "vtsh") || group_is(g, "pixl"))) continue;
        Str name = map_tag_name(m, t);
        if (!str_has_prefix(name, "rasterizer\\shaders\\")) continue;
        Microcode_Source src = make_source(Kind_Explicit, name, -1);
        if (group_is(g, "vtsh")) ok = microcode_read_vtsh(m, set, t, src);
        else ok = microcode_read_pixl(m, set, t, src);
    }
    in_rasg.free_all();
    if (!ok) return false;
    for (isize t = 0; t < m->ntags; t++) {
        Tag_Group g;
        u32 addr;
        if (!map_tag_group(m, t, &g, &addr)) continue;
        if (group_is(g, "rasg")) {
            isize base;
            if (!map_at(m, addr, 0xa4, &base)) return false;
            isize count = (isize)be32(m->b, base + 0x38);
            u32 ptr = be32(m->b, base + 0x3c);
            for (isize i = 0; i < count; i++) {
                isize e;
                if (!map_at(m, ptr + (u32)(0x20 * i), 0x20, &e)) return false;
                isize vs = map_tag_ref(m, e), ps = map_tag_ref(m, e + 0x10);
                Str name = S("");
                if (vs >= 0) name = map_tag_name(m, vs);
                else if (ps >= 0) name = map_tag_name(m, ps);
                Microcode_Source src = make_source(Kind_Explicit, name, i);
                if (vs >= 0 && !microcode_read_vtsh(m, set, vs, src)) return false;
                if (ps >= 0 && !microcode_read_pixl(m, set, ps, src)) return false;
            }
        } else if (group_is(g, "rmt2")) {
            isize base;
            if (!map_at(m, addr, 0x20, &base)) return false;
            Microcode_Source src = make_source(Kind_Template, map_tag_name(m, t), -1);
            isize vs = map_tag_ref(m, base);
            if (vs >= 0 && !microcode_read_vtsh(m, set, vs, src)) return false;
            isize ps = map_tag_ref(m, base + 0x10);
            if (ps >= 0 && !microcode_read_pixl(m, set, ps, src)) return false;
        } else if (group_is(g, "rmdf")) {
            if (!microcode_read_rmdf(m, set, map_tag_name(m, t), addr)) return false;
        }
    }
    return true;
}

static const char *const kind_name[4] = {"Explicit", "Template", "Shared", "Function"};

// --survey-microcode: what the maps hold, without compiling anything
void microcode_survey(Microcode_Set *set) {
    int by_kind[4][3] = {};
    int sets[256] = {};
    int multi = 0;
    for (Microcode_Shader &s : set->shaders) {
        by_kind[s.sources[0].kind][s.stage] += 1;
        for (Xbox_Constant &c : s.sources[0].constants) sets[c.set] += 1;
        if (s.sources.len > 1) multi += 1;
    }
    for (int k = 0; k < 4; k++) outfln("microcode: %s: vs %d, ps %d", kind_name[k], by_kind[k][VS], by_kind[k][PS]);
    outfln("microcode: %d unique (stage, microcode), %d with more than one source, %d errors", set->shaders.len, multi, set->errors);
    for (int i = 0; i < 256; i++) if (sets[i] > 0) outfln("microcode: register set %d: %d constants", i, sets[i]);
}

// --dump-microcode NAME: the sources and Xbox constant tables of every retail shader whose source name contains NAME
void microcode_dump(Microcode_Set *set, Str filter) {
    for (Microcode_Shader &s : set->shaders) {
        for (Microcode_Source &src : s.sources) {
            if (!str_contains(src.name, filter)) continue;
            outf("%016x %s %s %s explicit %d ep %d vt %d cat %d opt %d:", s.hash, stage_name[s.stage], kind_name[src.kind], src.name,
                 src.explicit_slot, src.ep, src.vt, src.category, src.option);
            static const char set_chars[] = "bifs";
            for (Xbox_Constant &c : src.constants) outf(" %s=%c%d[%d]", c.name, set_chars[c.set & 3], c.reg, c.count);
            outf("\n");
        }
    }
}
