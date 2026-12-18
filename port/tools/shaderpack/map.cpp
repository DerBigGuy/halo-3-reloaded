// Read-only access to a retail Halo 3 (cache version 11, Xbox 360, big-endian) .map: the header, the tag index, tag
// names and string ids, and the few tag layouts the shader pack needs. Offsets follow the earlier retail shader dump
// tool (tools/odin/h3shaders, git dd3aea268^) and Assembly's H3 layouts, checked against mainmenu.map and
// 010_jungle.map; the shader tag layouts are in microcode.cpp.
// A tag reference is 0x10 bytes: group tag, then the referenced tag's datum index at +0xc.
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

bool map_open(Str path, Map_File *m) {
    *m = Map_File{};
    Array<u8> b;
    if (!read_entire_file(path, &b)) {
        errfln("shaderpack: cannot read %s", path);
        return false;
    }
    if (b.len < 0x3000 || be32(b, 0) != 0x68656164 || be32(b, 4) != 11) {
        errfln("shaderpack: %s is not a Halo 3 (v11) cache file", path);
        b.free_all();
        return false;
    }
    u32 masks[4] = {be32(b, 0x46c), be32(b, 0x470), be32(b, 0x474), be32(b, 0x478)};
    m->path = path;
    m->b = b;
    m->vbase = be32(b, 0x2e8);
    m->tag_file = (isize)(u32)(be32(b, 0x47c + 8 * 2) + masks[2]);
    m->tag_size = (isize)be32(b, 0x480 + 16);
    u32 debug_mask = masks[0];
    m->names_at = (isize)(u32)(be32(b, 0x2b8) + debug_mask);
    m->nindex_at = (isize)(u32)(be32(b, 0x2c0) + debug_mask);
    m->nstrings = (isize)be32(b, 0x158);
    m->sidx_at = (isize)(u32)(be32(b, 0x160) + debug_mask);
    m->sdata_at = (isize)(u32)(be32(b, 0x164) + debug_mask);
    // shared.map and campaign.map hold resources only: no tag index
    if (be32(b, 0x10) == 0) return true;
    isize ih;
    if (!map_at(m, be32(b, 0x10), 0x28, &ih)) return false;
    m->ngroups = (isize)be32(b, ih);
    m->ntags = (isize)be32(b, ih + 8);
    if (!map_at(m, be32(b, ih + 4), 16 * m->ngroups, &m->groups)) return false;
    if (!map_at(m, be32(b, ih + 12), 8 * m->ntags, &m->tags)) return false;
    if (m->ntags != (isize)be32(b, 0x2b4)) {
        errfln("shaderpack: %s: tag count %d != name count %d", path, m->ntags, be32(b, 0x2b4));
        return false;
    }
    return true;
}

// tag-space pointer -> file offset (bounds-checked against the tag section)
bool map_at(Map_File *m, u32 ptr, isize size, isize *at) {
    isize o = (isize)ptr - (isize)m->vbase;
    if (ptr < m->vbase || o + size > m->tag_size) {
        errfln("shaderpack: %s: pointer %x (+%x) outside the tag section", m->path, ptr, size);
        *at = 0;
        return false;
    }
    *at = m->tag_file + o;
    return true;
}

// string id -> text (a copy: the map buffer is released after reading); "" for 0 or an id outside the table. Index in
// the low 16 bits, namespace in bits 16-23 (Assembly H3_StringIDs.xml).
Str map_sid(Map_File *m, u32 v) {
    static const u32 starts[9] = {0, 0x4b7, 0xa7d, 0xb0f, 0xbaf, 0xb63, 0xbbf, 0xbf0, 0xc04};
    u32 i = v & 0xffff, set = (v >> 16) & 0xff;
    u32 g = 0xffffffff;
    if (set == 0) {
        g = i >= 0x4b7 ? i - 0x4b7 + 0xc11 : i;
    } else if (set < 9) {
        g = starts[set] + i;
    }
    if (v == 0 || (isize)g >= m->nstrings) return S("");
    isize at = m->sdata_at + (isize)be32(m->b, m->sidx_at + 4 * (isize)g);
    TOOL_CHECK(at >= 0 && at <= m->b.len, "string id outside the map");
    return str_clone(str_until_nul(m->b.data + at, m->b.len - at));
}

bool map_tag_group(Map_File *m, isize t, Tag_Group *group, u32 *address) {
    *group = Tag_Group{};
    *address = 0;
    if (t < 0 || t >= m->ntags) return false;
    isize gi = (isize)(i16)be16(m->b, m->tags + 8 * t);
    *address = be32(m->b, m->tags + 8 * t + 4);
    if (gi < 0 || gi >= m->ngroups || *address == 0) return false;
    u32 g = be32(m->b, m->groups + 16 * gi);
    group->g[0] = (char)(g >> 24);
    group->g[1] = (char)(g >> 16);
    group->g[2] = (char)(g >> 8);
    group->g[3] = (char)g;
    return true;
}

// a view into the map buffer
Str map_tag_name(Map_File *m, isize t) {
    isize no = (isize)be32(m->b, m->nindex_at + 4 * t);
    isize at = m->names_at + no;
    TOOL_CHECK(at >= 0 && at <= m->b.len, "tag name outside the map");
    return str_until_nul(m->b.data + at, m->b.len - at);
}

// tag reference at file offset o -> tag index (-1 when null)
isize map_tag_ref(Map_File *m, isize o) {
    u32 datum = be32(m->b, o + 0xc);
    if (datum == 0xffffffff) return -1;
    return (isize)(datum & 0xffff);
}
