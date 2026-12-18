package main

// The retail Xenos shaders, by microcode: every compiled shader the game can bind, with the Xbox constant table the
// tag stores beside it and what the tags say it implements. The pack builders (xenos.odin, dxil.odin) translate each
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

import "core:fmt"
import "core:hash"
import "core:os"
import "core:slice"
import "core:strings"
import xenos "../xenos_spirv"

// D3DXREGISTER_SET
REGSET_BOOL :: 0
REGSET_INT4 :: 1
REGSET_FLOAT4 :: 2
REGSET_SAMPLER :: 3

Xbox_Constant :: struct {
	name:  string, // the parameter's string id text
	reg:   u16,
	count: u8,
	set:   u8, // D3DXREGISTER_SET
}

Microcode_Kind :: enum u8 {
	Explicit = 0, // rasterizer_globals explicit shader (vtsh / pixl)
	Template = 1, // render-method template's own vtsh / pixl (rmt2)
	Shared   = 2, // render-method definition's shared shaders (glvs / glps)
	Function = 3, // a D3D shader function the executable embeds (CreateVertexShader / CreatePixelShader)
}

// What one compiled shader implements, as the tags say.
Microcode_Source :: struct {
	kind:      Microcode_Kind,
	name:      string, // explicit shader, template, or render method definition (shaders\<type>)
	explicit:  int,    // explicit slot, -1 otherwise
	ep, vt:    int,    // entry point, vertex type (-1 when the tag does not say)
	category:  int,    // glps entry point selected per option of this category, -1 otherwise
	option:    int,
	constants: [dynamic]Xbox_Constant,
}

Microcode_Shader :: struct {
	hash:    u64,
	size:    int,
	stage:   Stage,
	sources: [dynamic]Microcode_Source,
	// --xenos (keep_code): the bytes the translator reads (port/tools/xenos_spirv translate_shader): the D3D shader
	// object (0x28 PS / 0x368 VS; zeros for an executable function, which has none) followed by the container's
	// virtual part, and the physical part (the hashed bytes)
	object:  []u8,
	ucode:   []u8,
	semantics: u64, // microcode_semantics of its container
}

// Resolve the authored mask binding from each compiled permutation's Xbox constant table.
guest_grid :: proc(s: ^Microcode_Shader) -> xenos.Guest_Grid {
	if s.stage != .PS {return {}}
	for src in s.sources {
		if !strings.has_prefix(src.name, "shaders\\cortana_templates\\") {continue}
		grid: xenos.Guest_Grid
		has_xform := false
		for c in src.constants {
			if c.set == REGSET_SAMPLER && c.name == "scanline_map" && c.reg < 32 {grid.sampler_mask = 1 << c.reg}
			if c.set == REGSET_FLOAT4 && c.name == "scanline_map_xform" && c.reg < 256 {
				grid.xform = u32(c.reg)
				has_xform = true
			}
		}
		if grid.sampler_mask != 0 && has_xform {return grid}
	}
	return {}
}

Microcode_Set :: struct {
	shaders: [dynamic]Microcode_Shader,
	index:   map[u64]int, // hash ~ stage -> shaders index
	read:    map[string]bool, // compiled shader elements already read (by map path and address)
	errors:  int,
	keep_code: bool, // keep each shader's object and physical bytes (--xenos)
}

microcode_key :: proc(h: u64, stage: Stage) -> u64 {return h ~ (u64(stage) + 1) * 0x9e3779b97f4a7c15}

// The semantics a microcode container declares: a vertex shader's vertex elements and interpolators, a pixel shader's
// interpolators (the words port/tools/xenos_spirv container_parse reads), as FNV-1a 64 over their big-endian bytes; 0
// when the container's record does not fit. The translation binds inputs and outputs by them, and the same microcode
// can declare different ones: Title Update 2's shared vertex shader 8 is vertex shader 1's microcode with its second
// interpolator Texcoord1 instead of Color0. The runtime computes the same (null_device.cpp shader_semantics).
microcode_semantics :: proc(c: []u8, stage: Stage) -> u64 {
	if len(c) < 0x24 {return 0}
	vsize := int(be32(c, 4))
	so := int(be32(c, 0x18))
	if vsize > len(c) || vsize % 4 != 0 || so % 4 != 0 || so < 0x24 || so + 0x24 > vsize {return 0}
	at, end := so + 0x20, vsize
	if stage == .VS {
		nint := u64((be32(c, so + 8) >> 20) & 0xf) + 1
		nve, npatch := u64(be32(c, so + 0x1c)), u64(be32(c, so + 0x20))
		base := u64(so + 0x24) + 4 * u64(be32(c, so + 0x18))
		if base + 4 * (nve + nint + npatch) > u64(vsize) {nint = 0}
		if base > u64(vsize) {return 0}
		at = int(base)
		end = int(min(base + 4 * (nve + nint), u64(vsize)))
	}
	return hash.fnv64a(c[at:end])
}

// The shader with this microcode and these semantics, and the hash the pack keys it by: the first one seen keeps the
// microcode's own hash, a later one that declares other semantics is kept apart under hash ~ semantics (the runtime
// looks for that first).
microcode_find :: proc(set: ^Microcode_Set, h, semantics: u64, stage: Stage) -> (key_hash: u64, index: int, found: bool) {
	i, ok := set.index[microcode_key(h, stage)]
	if !ok {return h, 0, false}
	if semantics == 0 || set.shaders[i].semantics == semantics {return h, i, true}
	v := h ~ semantics
	j, okv := set.index[microcode_key(v, stage)]
	return v, j, okv
}

// microcode and constants of the compiled shader element at tag-space address `element`
microcode_read_compiled :: proc(m: ^Map, set: ^Microcode_Set, element: u32, stage: Stage, src: Microcode_Source) -> bool {
	e := map_at(m, element, 0x50) or_return
	b := m.b
	rtp := be32(b, e + 0x4c)
	if rtp == 0 {return true} // no D3D object: nothing the game could bind
	ch := stage == .PS ? 0x28 : 0x368
	rt := map_at(m, rtp, ch + 12) or_return
	if be32(b, rt + ch) & 0xffffff00 != 0x102a1100 {
		fmt.eprintfln("shaderpack: %s: shader object %x has no microcode container at +%x", m.path, rtp, ch)
		set.errors += 1
		return false
	}
	psize := int(be32(b, rt + ch + 8))
	if psize <= 0 || psize % 4 != 0 {
		fmt.eprintfln("shaderpack: %s: shader object %x: physical size %d", m.path, rtp, psize)
		set.errors += 1
		return false
	}
	phys := map_at(m, be32(b, rt + 0x10), psize) or_return
	s := src
	s.constants = {}
	nc, cp := int(be32(b, e + 0x28)), be32(b, e + 0x2c)
	for c in 0 ..< nc {
		k := map_at(m, cp + u32(8 * c), 8) or_return
		append(&s.constants, Xbox_Constant{name = map_sid(m, be32(b, k)), reg = u16(be16(b, k + 4)), count = b[k + 6], set = b[k + 7]})
	}
	vsize := int(be32(b, rt + ch + 4))
	obj := map_at(m, rtp, ch + vsize) or_return
	h, i, found := microcode_find(set, hash.fnv64a(b[phys:][:psize]), microcode_semantics(b[obj + ch:][:vsize], stage), stage)
	if !found {
		i = len(set.shaders)
		set.index[microcode_key(h, stage)] = i
		sh := Microcode_Shader{hash = h, size = psize, stage = stage, semantics = microcode_semantics(b[obj + ch:][:vsize], stage)}
		if set.keep_code {
			sh.object = slice.clone(b[obj:][:ch + vsize])
			sh.ucode = slice.clone(b[phys:][:psize])
		}
		append(&set.shaders, sh)
	}
	// one source per distinct attribution (the same tag is read from every map that has it)
	for &o in set.shaders[i].sources {
		if o.kind == s.kind && o.name == s.name && o.explicit == s.explicit && o.ep == s.ep && o.vt == s.vt && o.category == s.category && o.option == s.option {return true}
	}
	s.name = strings.clone(s.name)
	append(&set.shaders[i].sources, s)
	return true
}

// The D3D shader functions an executable image embeds (--executable: the retail PE, whose data is big-endian): every
// microcode container in it, found by its magic and accepted when its sizes fit and its D3DX constant table parses.
// Container (big-endian words): magic 0x102a1100 | stage (0 pixel, 1 vertex), virtual size, physical size, ..,
// +0x10 the offset of the constant table's size word; the D3DXSHADER_CONSTANTTABLE follows that word (Size 0x1c,
// Creator, Version 0xfffe/0xffff...., Constants, ConstantInfo, Flags, Target; offsets from the table) with 20-byte
// D3DXSHADER_CONSTANTINFO records (Name, RegisterSet u16, RegisterIndex u16, RegisterCount u16, ..). The physical
// microcode follows the virtual part.
microcode_read_executable :: proc(path: string, set: ^Microcode_Set) -> (found: int, ok: bool) {
	data, err := os.read_entire_file(path, context.allocator)
	if err != nil {
		fmt.eprintfln("shaderpack: cannot read %s", path)
		return 0, false
	}
	defer delete(data)
	return microcode_read_executable_image(data, set), true
}

// The PC game itself (halo3.exe) keeps the shared shaders Title Update 2 added to the executable (rasterizer_main.cpp
// k_rasterizer_*_shader_8/9) as arrays of 32-bit words in its own, little-endian, byte order. The retail PE a player
// unpacks from a disc predates them, so the pack reads them from the game: the image with every word byte-swapped is
// read like a retail PE (functions already known from the retail PE or the maps are skipped).
microcode_read_game_executable :: proc(path: string, set: ^Microcode_Set) -> (found: int, ok: bool) {
	data, err := os.read_entire_file(path, context.allocator)
	if err != nil {
		fmt.eprintfln("shaderpack: cannot read %s", path)
		return 0, false
	}
	defer delete(data)
	for i := 0; i + 4 <= len(data); i += 4 {
		data[i], data[i + 3] = data[i + 3], data[i]
		data[i + 1], data[i + 2] = data[i + 2], data[i + 1]
	}
	return microcode_read_executable_image(data, set), true
}

microcode_read_executable_image :: proc(data: []u8, set: ^Microcode_Set) -> (found: int) {
	b := data
	n := len(b)
	for at := 0; at + 0x28 <= n; at += 4 {
		magic := be32(b, at)
		if magic & 0xffffff00 != 0x102a1100 || magic & 0xff > 1 {continue}
		stage: Stage = magic & 0xff == 1 ? .VS : .PS
		vsize, psize := int(be32(b, at + 4)), int(be32(b, at + 8))
		if vsize < 0x28 || vsize % 4 != 0 || vsize > 0x10000 || psize <= 0 || psize % 4 != 0 || psize > 0x10000 || at + vsize + psize > n {continue}
		ct_size_at := int(be32(b, at + 0x10))
		if ct_size_at < 0x14 || ct_size_at + 4 + 0x1c > vsize {continue}
		ct := at + ct_size_at + 4
		ct_size := int(be32(b, ct - 4))
		version := be32(b, ct + 8)
		if be32(b, ct) != 0x1c || ct_size < 0x1c || ct_size_at + 4 + ct_size > vsize || version >> 16 != (stage == .VS ? 0xfffe : 0xffff) {continue}
		count, info := int(be32(b, ct + 12)), int(be32(b, ct + 16))
		if count < 0 || count > 256 || (count > 0 && (info < 0x1c || info + 20 * count > ct_size)) {continue}
		src := Microcode_Source{kind = .Function, explicit = -1, ep = -1, vt = -1, category = -1, option = -1}
		good := true
		for c in 0 ..< count {
			k := ct + info + 20 * c
			name_at := int(be32(b, k))
			if name_at <= 0 || name_at >= ct_size {good = false; break}
			end := ct + name_at
			for end < ct + ct_size && b[end] != 0 {end += 1}
			if end >= ct + ct_size {good = false; break}
			append(&src.constants, Xbox_Constant{name = strings.clone(string(b[ct + name_at:end])), reg = u16(be16(b, k + 6)), count = u8(be16(b, k + 8)), set = u8(be16(b, k + 4))})
		}
		if !good {
			delete(src.constants)
			continue
		}
		phys := b[at + vsize:][:psize]
		semantics := microcode_semantics(b[at:][:vsize], stage)
		h, _, seen := microcode_find(set, hash.fnv64a(phys), semantics, stage)
		if seen {
			delete(src.constants) // the same shader is already known (a tag, or an earlier copy in the image)
			continue
		}
		src.name = fmt.aprintf("executable+0x%x", at)
		set.index[microcode_key(h, stage)] = len(set.shaders)
		sh := Microcode_Shader{hash = h, size = psize, stage = stage, semantics = semantics}
		if set.keep_code {
			// a function is the container alone: the translator reads it after an (absent, zeroed) shader object
			ch := stage == .PS ? 0x28 : 0x368
			sh.object = make([]u8, ch + vsize)
			copy(sh.object[ch:], b[at:][:vsize])
			sh.ucode = slice.clone(phys)
		}
		append(&set.shaders, sh)
		append(&set.shaders[len(set.shaders) - 1].sources, src)
		found += 1
		at += vsize + psize - 4
	}
	return found
}

// compiled shader block of a vtsh / pixl (at +0x14) or glvs / glps (at +0x10): (count, address)
microcode_shader_block :: proc(m: ^Map, addr: u32, at: int) -> (count: int, block: u32, ok: bool) {
	base := map_at(m, addr, at + 0xc) or_return
	return int(be32(m.b, base + at)), be32(m.b, base + at + 4), true
}

microcode_read_pixl :: proc(m: ^Map, set: ^Microcode_Set, t: int, src: Microcode_Source) -> bool {
	g, addr := map_tag_group(m, t) or_return
	if !group_is(g, "pixl") {return false}
	base := map_at(m, addr, 0x20) or_return
	count, blk := microcode_shader_block(m, addr, 0x14) or_return
	ne, eb := int(be32(m.b, base + 4)), be32(m.b, base + 8)
	for e in 0 ..< ne {
		k := map_at(m, eb + u32(2 * e), 2) or_return
		start, n := int(m.b[k]), int(m.b[k + 1])
		for p in 0 ..< n {
			if start + p >= count {set.errors += 1; continue}
			s := src
			s.ep = e
			microcode_read_compiled(m, set, blk + u32(0x50 * (start + p)), .PS, s)
		}
	}
	return true
}

microcode_read_vtsh :: proc(m: ^Map, set: ^Microcode_Set, t: int, src: Microcode_Source) -> bool {
	g, addr := map_tag_group(m, t) or_return
	if !group_is(g, "vtsh") {return false}
	base := map_at(m, addr, 0x20) or_return
	count, blk := microcode_shader_block(m, addr, 0x14) or_return
	ne, eb := int(be32(m.b, base + 4)), be32(m.b, base + 8)
	for e in 0 ..< ne {
		ee := map_at(m, eb + u32(0xc * e), 0xc) or_return
		nv, vb := int(be32(m.b, ee)), be32(m.b, ee + 4)
		for v in 0 ..< nv {
			k := map_at(m, vb + u32(2 * v), 2) or_return
			start, n := int(m.b[k]), int(m.b[k + 1])
			for p in 0 ..< n {
				if start + p >= count {set.errors += 1; continue}
				s := src
				s.ep = e
				s.vt = v
				microcode_read_compiled(m, set, blk + u32(0x50 * (start + p)), .VS, s)
			}
		}
	}
	return true
}

// one glvs / glps entry point element (0x10) at file offset o: the compiled shader it selects (or per option)
microcode_read_global_entry :: proc(m: ^Map, set: ^Microcode_Set, o: int, count: int, blk: u32, stage: Stage, src: Microcode_Source) -> bool {
	nd, dp := int(be32(m.b, o)), be32(m.b, o + 4)
	if nd > 0 {
		d := map_at(m, dp, 0x10) or_return
		cat := int(be32(m.b, d))
		no, op := int(be32(m.b, d + 4)), be32(m.b, d + 8)
		for opt in 0 ..< no {
			k := map_at(m, op + u32(4 * opt), 4) or_return
			idx := int(i32(be32(m.b, k)))
			if idx < 0 {continue}
			if idx >= count {set.errors += 1; continue}
			s := src
			s.category = cat
			s.option = opt
			microcode_read_compiled(m, set, blk + u32(0x50 * idx), stage, s)
		}
		return true
	}
	idx := int(i32(be32(m.b, o + 0xc)))
	if idx < 0 {return true}
	if idx >= count {set.errors += 1; return true}
	microcode_read_compiled(m, set, blk + u32(0x50 * idx), stage, src)
	return true
}

// the shared shaders of a render method definition (rmdf +0x34 glps, +0x44 glvs)
microcode_read_rmdf :: proc(m: ^Map, set: ^Microcode_Set, name: string, addr: u32) -> bool {
	base := map_at(m, addr, 0x54) or_return
	src := Microcode_Source{kind = .Shared, name = name, explicit = -1, ep = -1, vt = -1, category = -1, option = -1}
	if glps := map_tag_ref(m, base + 0x34); glps >= 0 {
		g, gaddr := map_tag_group(m, glps) or_return
		if !group_is(g, "glps") {return false}
		gb := map_at(m, gaddr, 0x1c) or_return
		count, blk := microcode_shader_block(m, gaddr, 0x10) or_return
		ne, ep := int(be32(m.b, gb)), be32(m.b, gb + 4)
		for e in 0 ..< ne {
			o := map_at(m, ep + u32(0x10 * e), 0x10) or_return
			s := src
			s.ep = e
			microcode_read_global_entry(m, set, o, count, blk, .PS, s) or_return
		}
	}
	if glvs := map_tag_ref(m, base + 0x44); glvs >= 0 {
		g, gaddr := map_tag_group(m, glvs) or_return
		if !group_is(g, "glvs") {return false}
		gb := map_at(m, gaddr, 0x1c) or_return
		count, blk := microcode_shader_block(m, gaddr, 0x10) or_return
		nv, vp := int(be32(m.b, gb)), be32(m.b, gb + 4)
		for v in 0 ..< nv {
			vo := map_at(m, vp + u32(0xc * v), 0xc) or_return
			ne, ep := int(be32(m.b, vo)), be32(m.b, vo + 4)
			for e in 0 ..< ne {
				o := map_at(m, ep + u32(0x10 * e), 0x10) or_return
				s := src
				s.ep = e
				s.vt = v
				microcode_read_global_entry(m, set, o, count, blk, .VS, s) or_return
			}
		}
	}
	return true
}

// the retail shaders of one map
map_read_microcode :: proc(m: ^Map, set: ^Microcode_Set) -> bool {
	// the vertex / pixel shader tags the rasterizer_globals slots reference; the others named rasterizer\shaders\<name>
	// (the HUD's chud_*) are explicit shaders known by name only (explicit -1)
	in_rasg := make(map[int]bool)
	defer delete(in_rasg)
	for t in 0 ..< m.ntags {
		g, addr, ok := map_tag_group(m, t)
		if !ok || !group_is(g, "rasg") {continue}
		base := map_at(m, addr, 0xa4) or_return
		count, ptr := int(be32(m.b, base + 0x38)), be32(m.b, base + 0x3c)
		for i in 0 ..< count {
			e := map_at(m, ptr + u32(0x20 * i), 0x20) or_return
			if vs := map_tag_ref(m, e); vs >= 0 {in_rasg[vs] = true}
			if ps := map_tag_ref(m, e + 0x10); ps >= 0 {in_rasg[ps] = true}
		}
	}
	for t in 0 ..< m.ntags {
		g, _, ok := map_tag_group(m, t)
		if !ok || t in in_rasg || !(group_is(g, "vtsh") || group_is(g, "pixl")) {continue}
		name := map_tag_name(m, t)
		if !strings.has_prefix(name, "rasterizer\\shaders\\") {continue}
		src := Microcode_Source{kind = .Explicit, name = name, explicit = -1, ep = -1, vt = -1, category = -1, option = -1}
		if group_is(g, "vtsh") {microcode_read_vtsh(m, set, t, src) or_return} else {microcode_read_pixl(m, set, t, src) or_return}
	}
	for t in 0 ..< m.ntags {
		g, addr, ok := map_tag_group(m, t)
		if !ok {continue}
		switch string(g[:]) {
		case "rasg":
			base := map_at(m, addr, 0xa4) or_return
			count, ptr := int(be32(m.b, base + 0x38)), be32(m.b, base + 0x3c)
			for i in 0 ..< count {
				e := map_at(m, ptr + u32(0x20 * i), 0x20) or_return
				vs, ps := map_tag_ref(m, e), map_tag_ref(m, e + 0x10)
				name := ""
				if vs >= 0 {name = map_tag_name(m, vs)} else if ps >= 0 {name = map_tag_name(m, ps)}
				src := Microcode_Source{kind = .Explicit, name = name, explicit = i, ep = -1, vt = -1, category = -1, option = -1}
				if vs >= 0 {microcode_read_vtsh(m, set, vs, src) or_return}
				if ps >= 0 {microcode_read_pixl(m, set, ps, src) or_return}
			}
		case "rmt2":
			base := map_at(m, addr, 0x20) or_return
			src := Microcode_Source{kind = .Template, name = map_tag_name(m, t), explicit = -1, ep = -1, vt = -1, category = -1, option = -1}
			if vs := map_tag_ref(m, base); vs >= 0 {microcode_read_vtsh(m, set, vs, src) or_return}
			if ps := map_tag_ref(m, base + 0x10); ps >= 0 {microcode_read_pixl(m, set, ps, src) or_return}
		case "rmdf":
			microcode_read_rmdf(m, set, map_tag_name(m, t), addr) or_return
		}
	}
	return true
}

// --survey-microcode: what the maps hold, without compiling anything
microcode_survey :: proc(set: ^Microcode_Set) {
	by_kind: [Microcode_Kind][Stage]int
	sets: [256]int
	multi := 0
	for &s in set.shaders {
		by_kind[s.sources[0].kind][s.stage] += 1
		for c in s.sources[0].constants {sets[c.set] += 1}
		if len(s.sources) > 1 {multi += 1}
	}
	for k in Microcode_Kind {fmt.printfln("microcode: %v: vs %d, ps %d", k, by_kind[k][.VS], by_kind[k][.PS])}
	fmt.printfln("microcode: %d unique (stage, microcode), %d with more than one source, %d errors", len(set.shaders), multi, set.errors)
	for n, i in sets {if n > 0 {fmt.printfln("microcode: register set %d: %d constants", i, n)}}
}

// --dump-microcode NAME: the sources and Xbox constant tables of every retail shader whose source name contains NAME
microcode_dump :: proc(set: ^Microcode_Set, filter: string) {
	for &s in set.shaders {
		for &src in s.sources {
			if !strings.contains(src.name, filter) {continue}
			fmt.printf("%016x %s %v %s explicit %d ep %d vt %d cat %d opt %d:", s.hash, stage_name[s.stage], src.kind, src.name, src.explicit, src.ep, src.vt, src.category, src.option)
			for c in src.constants {set_chars := "bifs"; fmt.printf(" %s=%c%d[%d]", c.name, set_chars[c.set & 3], c.reg, c.count)}
			fmt.println()
		}
	}
}
