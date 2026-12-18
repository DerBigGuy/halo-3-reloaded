package main

// Read-only access to a retail Halo 3 (cache version 11, Xbox 360, big-endian) .map: the header, the tag index, tag
// names and string ids, and the few tag layouts the shader pack needs. Offsets follow the earlier retail shader dump
// tool (tools/odin/h3shaders, git dd3aea268^) and Assembly's H3 layouts, checked against mainmenu.map and
// 010_jungle.map; the shader tag layouts are in microcode.odin.
// A tag reference is 0x10 bytes: group tag, then the referenced tag's datum index at +0xc.

import "core:fmt"
import "core:os"
import "core:strings"

Map :: struct {
	path:      string,
	b:         []u8,
	vbase:     u32, // tag-space virtual base
	tag_file:  int, // file offset of the tag section
	tag_size:  int,
	names_at:  int,
	nindex_at: int,
	sidx_at:   int,
	sdata_at:  int,
	nstrings:  int,
	ngroups:   int,
	groups:    int,
	ntags:     int,
	tags:      int,
}

be32 :: proc(b: []u8, o: int) -> u32 {return u32(b[o]) << 24 | u32(b[o + 1]) << 16 | u32(b[o + 2]) << 8 | u32(b[o + 3])}
be16 :: proc(b: []u8, o: int) -> u32 {return u32(b[o]) << 8 | u32(b[o + 1])}

fourcc :: proc(v: u32) -> [4]u8 {return {u8(v >> 24), u8(v >> 16), u8(v >> 8), u8(v)}}

map_open :: proc(path: string) -> (m: Map, ok: bool) {
	b, err := os.read_entire_file(path, context.allocator)
	if err != nil {
		fmt.eprintfln("shaderpack: cannot read %s", path)
		return
	}
	if len(b) < 0x3000 || be32(b, 0) != 0x68656164 || be32(b, 4) != 11 {
		fmt.eprintfln("shaderpack: %s is not a Halo 3 (v11) cache file", path)
		return
	}
	masks := [4]u32{be32(b, 0x46c), be32(b, 0x470), be32(b, 0x474), be32(b, 0x478)}
	m.path = path
	m.b = b
	m.vbase = be32(b, 0x2e8)
	m.tag_file = int(be32(b, 0x47c + 8 * 2) + masks[2])
	m.tag_size = int(be32(b, 0x480 + 16))
	debug_mask := masks[0]
	m.names_at = int(be32(b, 0x2b8) + debug_mask)
	m.nindex_at = int(be32(b, 0x2c0) + debug_mask)
	m.nstrings = int(be32(b, 0x158))
	m.sidx_at = int(be32(b, 0x160) + debug_mask)
	m.sdata_at = int(be32(b, 0x164) + debug_mask)
	// shared.map and campaign.map hold resources only: no tag index
	if be32(b, 0x10) == 0 {return m, true}
	ih, ih_ok := map_at(&m, be32(b, 0x10), 0x28)
	if !ih_ok {return}
	m.ngroups = int(be32(b, ih))
	m.ntags = int(be32(b, ih + 8))
	m.groups, ok = map_at(&m, be32(b, ih + 4), 16 * m.ngroups)
	if !ok {return}
	m.tags, ok = map_at(&m, be32(b, ih + 12), 8 * m.ntags)
	if !ok {return}
	if m.ntags != int(be32(b, 0x2b4)) {
		fmt.eprintfln("shaderpack: %s: tag count %d != name count %d", path, m.ntags, be32(b, 0x2b4))
		return m, false
	}
	return m, true
}

// tag-space pointer -> file offset (bounds-checked against the tag section)
map_at :: proc(m: ^Map, ptr: u32, size: int) -> (int, bool) {
	o := int(ptr) - int(m.vbase)
	if ptr < m.vbase || o + size > m.tag_size {
		fmt.eprintfln("shaderpack: %s: pointer %x (+%x) outside the tag section", m.path, ptr, size)
		return 0, false
	}
	return m.tag_file + o, true
}

// string id -> text (a copy: the map buffer is released after reading); "" for 0 or an id outside the table. Index in the low 16 bits, namespace in bits 16-23
// (Assembly H3_StringIDs.xml).
map_sid :: proc(m: ^Map, v: u32) -> string {
	starts := [9]u32{0, 0x4b7, 0xa7d, 0xb0f, 0xbaf, 0xb63, 0xbbf, 0xbf0, 0xc04}
	i, set := v & 0xffff, (v >> 16) & 0xff
	g: u32 = 0xffffffff
	if set == 0 {
		g = i >= 0x4b7 ? i - 0x4b7 + 0xc11 : i
	} else if set < 9 {
		g = starts[set] + i
	}
	if v == 0 || int(g) >= m.nstrings {return ""}
	return strings.clone(string(cstring(raw_data(m.b[m.sdata_at + int(be32(m.b, m.sidx_at + 4 * int(g))):]))))
}

map_tag_group :: proc(m: ^Map, t: int) -> (group: [4]u8, address: u32, ok: bool) {
	if t < 0 || t >= m.ntags {return}
	gi := int(i16(be16(m.b, m.tags + 8 * t)))
	address = be32(m.b, m.tags + 8 * t + 4)
	if gi < 0 || gi >= m.ngroups || address == 0 {return}
	return fourcc(be32(m.b, m.groups + 16 * gi)), address, true
}

map_tag_name :: proc(m: ^Map, t: int) -> string {
	no := int(be32(m.b, m.nindex_at + 4 * t))
	return string(cstring(raw_data(m.b[m.names_at + no:])))
}

// tag reference at file offset o -> tag index (-1 when null)
map_tag_ref :: proc(m: ^Map, o: int) -> int {
	datum := be32(m.b, o + 0xc)
	if datum == 0xffffffff {return -1}
	return int(datum & 0xffff)
}

group_is :: proc(g: [4]u8, s: string) -> bool {g := g; return string(g[:]) == s}
