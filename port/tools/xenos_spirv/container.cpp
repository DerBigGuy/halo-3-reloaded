// Xbox 360 D3D compiled-shader container, as stored in retail Halo 3 tags (big-endian):
//
//   D3D shader object: D3DPixelShader (0x28 bytes) / D3DVertexShader (0x368 bytes incl. bind state), then
//   container (virtual part), at object + 0x28 / + 0x368:
//     +0x00 flags 0x102a11xx (xx: 0 pixel, 1 vertex)
//     +0x04 virtual size        +0x08 physical size
//     +0x0c offset of the .updb debug path record (u32 length + "\\bungiecache01\shader_symbols\...updb")
//     +0x10 constant table offset (0 in tags: stripped)
//     +0x14 definition table offset (0: none)
//     +0x18 shader record offset
//   definition table (literal constants, `def` / `defi`):
//     +0x00 0, +0x04 float def block mask (bit k: c[252-4k .. 255-4k]), +0x08 int def count, +0x0c 0,
//     +0x10 size of what follows, then float defs {u16 register (PS: 256+), u16 float count, u32 physical offset}
//     terminated by 0, then int defs {u16 key, u16 count, count x u32 loop constant}, terminated by 0.
//   shader record:
//     +0x00 physical offset of the microcode (after the literal constant pool), +0x04 microcode size,
//     +0x08 VS: bits 20-23 interpolator count - 1; PS: program flags
//     +0x0c, +0x10 flags, +0x14 register info,
//     VS: +0x18 1, +0x1c vertex element count, +0x20 patch address count, then u32 0x290?, vertex elements
//         {address:12 (vfetch instruction), usage:4, usage index:4, group:4}, interpolators
//         {usage index:4, usage:4, o register:4, mask:4, slot:4}, then the export patch addresses
//     PS: +0x18 interpolator masks (low 16: registers fed, high 16: ?), +0x1c PS flags (bit 5: param gen),
//         then interpolators {usage index:4, usage:4, r register:4, mask:4}
//   physical part: literal float pool (float defs point into it), then the microcode.
//
// Layout recovered from the retail corpus (tmp/ucode_spirv/reports/01_halo3_microcode_census.md): every one of
// the 8,327 retail Halo 3 shaders parses with these rules.
#define TOOL_LIBRARY // a library of the tools that link it (shaderpack): no entry point here
#include "xenos.h"

namespace xenos {

// a big-endian dword of b at o (bounds-checked)
static inline u32 rd32(Slice<u8> b, isize o) {
    TOOL_CHECK(o >= 0 && o + 4 <= b.len, "container read out of range");
    return be32_at(b.data + o);
}

// object: the D3D shader object bytes followed by the container's virtual part; phys: the physical part
Parse_Error container_parse(Slice<u8> object, Slice<u8> phys, Stage stage, Container *c) {
    *c = Container{};
    isize ch = stage == Stage_Pixel ? 0x28 : 0x368;
    if (object.len < ch + 0x24) return Parse_Bad_Size;
    Slice<u8> o = {object.data + ch, object.len - ch};
    u32 magic = rd32(o, 0);
    if ((magic & 0xffffff00) != 0x102a1100) return Parse_Bad_Magic;
    c->stage = stage;
    c->magic_flags = magic & 0xff;
    if (((magic & 1) != 0) != (stage == Stage_Vertex)) return Parse_Bad_Magic;
    isize vsize = (isize)rd32(o, 4);
    isize psize = (isize)rd32(o, 8);
    if (vsize > o.len || psize != phys.len) return Parse_Bad_Size;
    isize dto = (isize)rd32(o, 0x14);
    isize so = (isize)rd32(o, 0x18);
    if (so < 0x24 || so + 0x20 > vsize) return Parse_Bad_Record;
    isize phys_off = (isize)rd32(o, so);
    isize size = (isize)rd32(o, so + 4);
    if (phys_off + size > psize || size % 4 != 0 || size == 0) return Parse_Bad_Record;
    c->ucode.resize(size / 4);
    for (isize i = 0; i < size / 4; i++) c->ucode[i] = rd32(phys, phys_off + 4 * i);
    c->flags8 = rd32(o, so + 8);
    c->flags_c = rd32(o, so + 0xc);
    c->flags10 = rd32(o, so + 0x10);
    c->reg_info = rd32(o, so + 0x14);
    // literal constants
    if (dto != 0) {
        if (dto + 0x14 > vsize) return Parse_Bad_Defs;
        c->def_mask = rd32(o, dto + 4);
        isize nint = (isize)rd32(o, dto + 8);
        isize dsize = (isize)rd32(o, dto + 0x10);
        isize at = dto + 0x14;
        isize end = at + dsize;
        if (end > vsize) return Parse_Bad_Defs;
        while (at + 4 <= end) {
            u32 w = rd32(o, at);
            if (w == 0) {
                at += 4;
                break;
            }
            u32 reg = w >> 16;
            u32 count = w & 0xffff;
            isize off = (isize)rd32(o, at + 4);
            at += 8;
            if (count % 4 != 0 || off + (isize)count * 4 > phys_off) return Parse_Bad_Defs;
            u32 base = reg;
            if (stage == Stage_Pixel) {
                if (base < 256) return Parse_Bad_Defs;
                base -= 256;
            }
            for (u32 k = 0; k < count / 4; k++) {
                Float_Def d = {};
                d.reg = base + k;
                for (isize j = 0; j < 4; j++) d.value[j] = rd32(phys, off + 16 * (isize)k + 4 * j);
                c->float_defs.push(d);
            }
        }
        for (isize n = 0; n < nint; n++) {
            if (at + 4 > end) return Parse_Bad_Defs;
            u32 w = rd32(o, at);
            if (w == 0) break;
            isize count = (isize)(w & 0xffff);
            at += 4;
            for (isize k = 0; k < count; k++) {
                if (at + 4 > end) return Parse_Bad_Defs;
                c->int_defs.push(Int_Def{(w >> 16) + (u32)k, rd32(o, at)});
                at += 4;
            }
        }
    }
    // semantics
    if (stage == Stage_Vertex) {
        isize nint = (isize)((c->flags8 >> 20) & 0xf) + 1;
        isize nve = (isize)rd32(o, so + 0x1c);
        isize npatch = (isize)rd32(o, so + 0x20);
        isize at = so + 0x24 + 4 * (isize)rd32(o, so + 0x18);
        if (at + 4 * (nve + nint + npatch) > vsize) {
            // tolerate a missing tail (a record without interpolators)
            nint = 0;
        }
        for (isize n = 0; n < nve; n++) {
            if (at + 4 > vsize) return Parse_Bad_Record;
            u32 w = rd32(o, at);
            c->vertex_elements.push(Vertex_Element{w & 0xfff, (w >> 12) & 0xf, (w >> 16) & 0xf, w >> 20});
            at += 4;
        }
        for (isize n = 0; n < nint; n++) {
            if (at + 4 > vsize) break;
            u32 w = rd32(o, at);
            c->interpolators.push(Interpolator{(w >> 4) & 0xf, w & 0xf, (w >> 8) & 0xf, (w >> 12) & 0xf, w >> 16});
            at += 4;
        }
        for (isize n = 0; n < npatch; n++) {
            if (at + 4 > vsize) break;
            c->patch_addresses.push(rd32(o, at));
            at += 4;
        }
    } else {
        c->ps_masks = rd32(o, so + 0x18);
        c->ps_flags = rd32(o, so + 0x1c);
        isize at = so + 0x20;
        while (at + 4 <= vsize) {
            u32 w = rd32(o, at);
            c->interpolators.push(Interpolator{(w >> 4) & 0xf, w & 0xf, (w >> 8) & 0xf, (w >> 12) & 0xf, w >> 16});
            at += 4;
        }
    }
    return Parse_None;
}

void container_destroy(Container *c) {
    c->ucode.free_all();
    c->float_defs.free_all();
    c->int_defs.free_all();
    c->vertex_elements.free_all();
    c->interpolators.free_all();
    c->patch_addresses.free_all();
}

} // namespace xenos
