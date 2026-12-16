package xenos

// Fixed host modules the device pairs with translated shaders.
//
// Tessellated draws (DrawIndexedTessellatedVertices: Halo 3's water, D3DTPT_TRIPATCH in D3DTM_ADAPTIVE): host
// pipeline = tess_vs -> tess_tcs -> the translated Tessellation_Eval module (the guest vertex shader, which fetches
// everything itself by patch index, Xenia's kTriangleDomainPatchIndexed) -> the translated pixel shader. As Xenia's
// tessellation_adaptive.vs + adaptive_triangle.hs (3-Clause BSD):
//   - the draw's "index buffer" is the factor buffer (three float32 edge factors per patch, in the guest byte order
//     XeSystem.tessellation.z names), bound as 32-bit indices with patchControlPoints 3: gl_VertexIndex is a factor's
//     bits, and tess_vs passes factor + 1, clamped to XeSystem.tessellation.xy (VGT_HOS_MIN / MAX_TESS_LEVEL + 1);
//   - tess_tcs (OutputVertices 1): guest edge 0 is v0 -> v1, 1 is v1 -> v2, 2 is v2 -> v0; Vulkan's TessLevelOuter 0
//     is the U0 edge (v1 -> v2), 1 the V0 edge (v2 -> v0), 2 the W0 edge (v0 -> v1); the inner level is the least of
//     the edges. The TES numbers its patch by gl_PrimitiveID + XeSystem.vertex.x.

@(private)
helper_system_block :: proc(b: ^Builder) -> u32 {
	uv4 := b.t_uvec[4]
	v4 := b.t_vec[4]
	mem4 := type_array(b, uv4, 4, 16)
	planes := type_array(b, v4, SYS_CLIP_PLANES, 16)
	st := type_struct(b, v4, v4, v4, uv4, v4, mem4, v4, uv4, v4, planes)
	decorate(b, st, .Block)
	for o, i in SYS_MEMBER_OFFSETS {member_decorate(b, st, u32(i), .Offset, o)}
	name(b, st, "XeSystem")
	sys := global_var(b, .Uniform, st)
	decorate(b, sys, .DescriptorSet, SET_CONSTANTS)
	decorate(b, sys, .Binding, BINDING_SYSTEM)
	return sys
}

// version: the pack's SPIR-V version (SPIRV_VERSION_1_5 for ABI 7), as the translated modules it is linked with
helper_tess_vs :: proc(allocator := context.allocator, meta: ^Module_Meta = nil, version: u32 = SPIRV_VERSION_1_6) -> []u32 {
	b: Builder
	builder_init(&b, allocator)
	b.version = version
	capability(&b, 1)
	emit(&b.memory_model, .MemoryModel, 0, 1)
	sys := helper_system_block(&b)
	vi := global_var(&b, .Input, b.t_int)
	decorate(&b, vi, .BuiltIn, u32(BuiltIn.VertexIndex))
	out := global_var(&b, .Output, b.t_float)
	decorate(&b, out, .Location, 0)
	name(&b, out, "out_edge_factor")
	fn := id(&b)
	ft := type_get(&b, .TypeFunction, b.t_void)
	op0(&b, .Function, b.t_void, fn, 0, ft)
	label(&b, id(&b))
	if meta != nil {meta.system_rows |= 1 << sys_row(.Tessellation)}
	tess := load(&b, b.t_vec[4], access(&b, type_ptr(&b, .Uniform, b.t_vec[4]), sys, const_u32(&b, u32(Sys.Tessellation))))
	endian := bitcast(&b, b.t_uint, extract(&b, b.t_float, tess, 2))
	w := bitcast(&b, b.t_uint, load(&b, b.t_int, vi))
	u := b.t_uint
	shl :: proc(b: ^Builder, x: u32, n: u32) -> u32 {return op1(b, .ShiftLeftLogical, b.t_uint, x, const_u32(b, n))}
	shr :: proc(b: ^Builder, x: u32, n: u32) -> u32 {return op1(b, .ShiftRightLogical, b.t_uint, x, const_u32(b, n))}
	and :: proc(b: ^Builder, x: u32, m: u32) -> u32 {return op1(b, .BitwiseAnd, b.t_uint, x, const_u32(b, m))}
	or :: proc(b: ^Builder, x, y: u32) -> u32 {return op1(b, .BitwiseOr, b.t_uint, x, y)}
	s8in16 := or(&b, shl(&b, and(&b, w, 0x00ff00ff), 8), and(&b, shr(&b, w, 8), 0x00ff00ff))
	s16in32 := or(&b, shl(&b, w, 16), shr(&b, w, 16))
	s8in32 := or(&b, shl(&b, s8in16, 16), shr(&b, s8in16, 16))
	is :: proc(b: ^Builder, e: u32, v: u32) -> u32 {return op1(b, .IEqual, b.t_bool, e, const_u32(b, v))}
	r := select(&b, u, is(&b, endian, 1), s8in16, w)
	r = select(&b, u, is(&b, endian, 2), s8in32, r)
	r = select(&b, u, is(&b, endian, 3), s16in32, r)
	factor := arith(&b, .FAdd, b.t_float, bitcast(&b, b.t_float, r), const_f32(&b, 1))
	factor = ext(&b, b.t_float, .NClamp, factor, extract(&b, b.t_float, tess, 0), extract(&b, b.t_float, tess, 1))
	store(&b, out, factor)
	op0(&b, .Return)
	op0(&b, .FunctionEnd)
	ep := str_words("main")
	head := make([dynamic]u32, context.temp_allocator)
	append(&head, 0, fn) // Vertex
	append(&head, ..ep[:])
	append(&head, vi, out, sys)
	emitv(&b.entry_points, .EntryPoint, {}, head[:])
	words := builder_finish(&b, allocator)
	builder_destroy(&b)
	return words
}

helper_tess_tcs :: proc(allocator := context.allocator, version: u32 = SPIRV_VERSION_1_6) -> []u32 {
	b: Builder
	builder_init(&b, allocator)
	b.version = version
	capability(&b, 1)
	capability(&b, 3) // Tessellation
	emit(&b.memory_model, .MemoryModel, 0, 1)
	f := b.t_float
	in_t := type_array(&b, f, 32) // gl_MaxPatchVertices
	factors := global_var(&b, .Input, in_t)
	decorate(&b, factors, .Location, 0)
	name(&b, factors, "in_edge_factor")
	outer := global_var(&b, .Output, type_array(&b, f, 4))
	inner := global_var(&b, .Output, type_array(&b, f, 2))
	decorate(&b, outer, .BuiltIn, 11); decorate(&b, outer, Decoration(15)) // TessLevelOuter, Patch
	decorate(&b, inner, .BuiltIn, 12); decorate(&b, inner, Decoration(15)) // TessLevelInner, Patch
	fn := id(&b)
	ft := type_get(&b, .TypeFunction, b.t_void)
	op0(&b, .Function, b.t_void, fn, 0, ft)
	label(&b, id(&b))
	pin := type_ptr(&b, .Input, f)
	pout := type_ptr(&b, .Output, f)
	e: [3]u32
	for k in u32(0) ..< 3 {e[k] = load(&b, f, access(&b, pin, factors, const_u32(&b, k)))}
	store(&b, access(&b, pout, outer, const_u32(&b, 0)), e[1]) // U0: v1 -> v2
	store(&b, access(&b, pout, outer, const_u32(&b, 1)), e[2]) // V0: v2 -> v0
	store(&b, access(&b, pout, outer, const_u32(&b, 2)), e[0]) // W0: v0 -> v1
	store(&b, access(&b, pout, outer, const_u32(&b, 3)), e[0]) // (quads only)
	m := ext(&b, f, .FMin, ext(&b, f, .FMin, e[0], e[1]), e[2])
	store(&b, access(&b, pout, inner, const_u32(&b, 0)), m)
	store(&b, access(&b, pout, inner, const_u32(&b, 1)), m) // (quads only)
	op0(&b, .Return)
	op0(&b, .FunctionEnd)
	ep := str_words("main")
	head := make([dynamic]u32, context.temp_allocator)
	append(&head, 1, fn) // TessellationControl
	append(&head, ..ep[:])
	append(&head, factors, outer, inner)
	emitv(&b.entry_points, .EntryPoint, {}, head[:])
	emit(&b.exec_modes, .ExecutionMode, fn, 26, 1) // OutputVertices 1
	words := builder_finish(&b, allocator)
	builder_destroy(&b)
	return words
}

// Rectangle lists (D3DPT_RECTLIST): the Xenos makes each three vertices a screen-aligned rectangle, the fourth corner
// mirrored across the longest edge (the diagonal). A host geometry shader does it, as Xenia's built-in rectangle-list
// geometry shader (spirv_builtin_geometry_shader.cc, 3-Clause BSD): the longest edge picks the strip order (12: 0123,
// 20: 1203, 01: 2013) and the fourth vertex is v1 - v0 + v2 for the position, the clip distances and every
// interpolator. One module per set of vertex shader outputs (`locations`, the translated VS's interface mask).
helper_rect_gs :: proc(locations: u32, allocator := context.allocator, version: u32 = SPIRV_VERSION_1_6) -> []u32 {
	b: Builder
	builder_init(&b, allocator)
	b.version = version
	capability(&b, 1)
	capability(&b, 2) // Geometry
	capability(&b, 32) // ClipDistance
	emit(&b.memory_model, .MemoryModel, 0, 1)
	v4 := b.t_vec[4]
	f := b.t_float
	i := b.t_int
	interface := make([dynamic]u32, context.temp_allocator)
	in_pos := global_var(&b, .Input, type_array(&b, v4, 3))
	decorate(&b, in_pos, .BuiltIn, u32(BuiltIn.Position))
	cd_t := type_array(&b, f, SYS_CLIP_PLANES)
	in_cd := global_var(&b, .Input, type_array(&b, cd_t, 3))
	decorate(&b, in_cd, .BuiltIn, 3) // ClipDistance
	out_pos := global_var(&b, .Output, v4)
	decorate(&b, out_pos, .BuiltIn, u32(BuiltIn.Position))
	out_cd := global_var(&b, .Output, cd_t)
	decorate(&b, out_cd, .BuiltIn, 3)
	append(&interface, in_pos, in_cd, out_pos, out_cd)
	ins, outs: [32]u32
	for l in u32(0) ..< 32 {
		if locations & (1 << l) == 0 {continue}
		ins[l] = global_var(&b, .Input, type_array(&b, v4, 3))
		decorate(&b, ins[l], .Location, l)
		outs[l] = global_var(&b, .Output, v4)
		decorate(&b, outs[l], .Location, l)
		append(&interface, ins[l], outs[l])
	}
	fn := id(&b)
	ft := type_get(&b, .TypeFunction, b.t_void)
	op0(&b, .Function, b.t_void, fn, 0, ft)
	label(&b, id(&b))
	piv4 := type_ptr(&b, .Input, v4)
	picd := type_ptr(&b, .Input, cd_t)
	pin_v4 := piv4
	ci :: proc(b: ^Builder, v: i32) -> u32 {return const_i32(b, v)}
	// squared edge lengths: [0] 12, [1] 20, [2] 01
	edge: [3]u32
	for k in 0 ..< 3 {
		p0 := load(&b, v4, access(&b, piv4, in_pos, ci(&b, i32((1 + k) % 3))))
		p1 := load(&b, v4, access(&b, piv4, in_pos, ci(&b, i32((2 + k) % 3))))
		dx := arith(&b, .FSub, f, extract(&b, f, p1, 0), extract(&b, f, p0, 0))
		dy := arith(&b, .FSub, f, extract(&b, f, p1, 1), extract(&b, f, p0, 1))
		edge[k] = arith(&b, .FAdd, f, arith(&b, .FMul, f, dx, dx), arith(&b, .FMul, f, dy, dy))
	}
	gt :: proc(b: ^Builder, x, y: u32) -> u32 {return op1(b, .FOrdGreaterThan, b.t_bool, x, y)}
	first := select(&b, i, op1(&b, .LogicalAnd, b.t_bool, gt(&b, edge[0], edge[1]), gt(&b, edge[0], edge[2])), ci(&b, 0),
		select(&b, i, gt(&b, edge[1], edge[2]), ci(&b, 1), ci(&b, 2)))
	vi: [3]u32
	vi[0] = first
	for k in 1 ..< 3 {
		n := op1(&b, .IAdd, i, first, ci(&b, i32(k)))
		vi[k] = select(&b, i, op1(&b, .SLessThan, b.t_bool, n, ci(&b, 3)), n, op1(&b, .ISub, i, n, ci(&b, 3)))
	}
	for k in 0 ..< 3 {
		for l in u32(0) ..< 32 {
			if ins[l] == 0 {continue}
			store(&b, outs[l], load(&b, v4, access(&b, pin_v4, ins[l], vi[k])))
		}
		store(&b, out_pos, load(&b, v4, access(&b, piv4, in_pos, vi[k])))
		store(&b, out_cd, load(&b, cd_t, access(&b, picd, in_cd, vi[k])))
		op0(&b, .EmitVertex)
	}
	mirror :: proc(b: ^Builder, ty: u32, a, c, d: u32) -> u32 {
		// c - a + d (v1 - v0 + v2); arith marks it NoContraction, as Xenia
		return arith(b, .FAdd, ty, arith(b, .FSub, ty, c, a), d)
	}
	for l in u32(0) ..< 32 {
		if ins[l] == 0 {continue}
		a := load(&b, v4, access(&b, pin_v4, ins[l], vi[0]))
		c := load(&b, v4, access(&b, pin_v4, ins[l], vi[1]))
		d := load(&b, v4, access(&b, pin_v4, ins[l], vi[2]))
		store(&b, outs[l], mirror(&b, v4, a, c, d))
	}
	{
		a := load(&b, v4, access(&b, piv4, in_pos, vi[0]))
		c := load(&b, v4, access(&b, piv4, in_pos, vi[1]))
		d := load(&b, v4, access(&b, piv4, in_pos, vi[2]))
		store(&b, out_pos, mirror(&b, v4, a, c, d))
		pf := type_ptr(&b, .Input, f)
		po := type_ptr(&b, .Output, f)
		for k in u32(0) ..< SYS_CLIP_PLANES {
			ca := load(&b, f, access(&b, pf, in_cd, vi[0], const_u32(&b, k)))
			cc := load(&b, f, access(&b, pf, in_cd, vi[1], const_u32(&b, k)))
			cdd := load(&b, f, access(&b, pf, in_cd, vi[2], const_u32(&b, k)))
			store(&b, access(&b, po, out_cd, const_u32(&b, k)), mirror(&b, f, ca, cc, cdd))
		}
	}
	op0(&b, .EmitVertex)
	op0(&b, .EndPrimitive)
	op0(&b, .Return)
	op0(&b, .FunctionEnd)
	ep := str_words("main")
	head := make([dynamic]u32, context.temp_allocator)
	append(&head, 3, fn) // Geometry
	append(&head, ..ep[:])
	append(&head, ..interface[:])
	emitv(&b.entry_points, .EntryPoint, {}, head[:])
	emit(&b.exec_modes, .ExecutionMode, fn, 22) // Triangles
	emit(&b.exec_modes, .ExecutionMode, fn, 0, 1) // Invocations 1
	emit(&b.exec_modes, .ExecutionMode, fn, 29) // OutputTriangleStrip
	emit(&b.exec_modes, .ExecutionMode, fn, 26, 4) // OutputVertices 4
	words := builder_finish(&b, allocator)
	builder_destroy(&b)
	return words
}

// Rectangle lists without a geometry stage (MoltenVK has none): the same four corners from a tessellator. The draw is
// a patch list of three control points (the guest's three vertices run through the translated vertex shader as they
// do for helper_rect_gs); the tessellation control stage passes them on with every level 1; the evaluation stage
// (quad domain: one quad, its corners (u, v) = (0,0) (1,0) (0,1) (1,1)) places each corner as A + u (B - A) + v (C - A),
// where A is the right-angle vertex, the one the longest edge does not touch (helper_rect_gs's vi[0]), and B, C the
// others, so (1,1) is B - A + C, the mirrored fourth vertex. Position, clip distances and every interpolator are
// affine in the corner, as in the geometry shader. One module for both stages (two entry points, both "main"), per set
// of vertex shader outputs.
helper_rect_tess :: proc(locations: u32, allocator := context.allocator, version: u32 = SPIRV_VERSION_1_6) -> []u32 {
	b: Builder
	builder_init(&b, allocator)
	b.version = version
	capability(&b, 1)
	capability(&b, 3) // Tessellation
	capability(&b, 32) // ClipDistance
	emit(&b.memory_model, .MemoryModel, 0, 1)
	v4 := b.t_vec[4]
	f := b.t_float
	i := b.t_int
	cd_t := type_array(&b, f, SYS_CLIP_PLANES)
	// stage inputs (the vertex shader's outputs, per control point): the control stage reads them, the evaluation stage
	// reads what the control stage writes (a separate output set, three control points)
	in_pos := global_var(&b, .Input, type_array(&b, v4, 32))
	decorate(&b, in_pos, .BuiltIn, u32(BuiltIn.Position))
	in_cd := global_var(&b, .Input, type_array(&b, cd_t, 32))
	decorate(&b, in_cd, .BuiltIn, 3)
	tcs_pos := global_var(&b, .Output, type_array(&b, v4, 3))
	decorate(&b, tcs_pos, .BuiltIn, u32(BuiltIn.Position))
	tcs_cd := global_var(&b, .Output, type_array(&b, cd_t, 3))
	decorate(&b, tcs_cd, .BuiltIn, 3)
	invocation := global_var(&b, .Input, i)
	decorate(&b, invocation, .BuiltIn, 8) // InvocationId
	outer := global_var(&b, .Output, type_array(&b, f, 4))
	inner := global_var(&b, .Output, type_array(&b, f, 2))
	decorate(&b, outer, .BuiltIn, 11); decorate(&b, outer, Decoration(15)) // TessLevelOuter, Patch
	decorate(&b, inner, .BuiltIn, 12); decorate(&b, inner, Decoration(15)) // TessLevelInner, Patch
	tcs_interface := make([dynamic]u32, context.temp_allocator)
	append(&tcs_interface, in_pos, in_cd, tcs_pos, tcs_cd, invocation, outer, inner)
	// evaluation stage: its own inputs (the control stage's outputs) and outputs
	te_pos := global_var(&b, .Input, type_array(&b, v4, 32))
	decorate(&b, te_pos, .BuiltIn, u32(BuiltIn.Position))
	te_cd := global_var(&b, .Input, type_array(&b, cd_t, 32))
	decorate(&b, te_cd, .BuiltIn, 3)
	coord := global_var(&b, .Input, b.t_vec[3])
	decorate(&b, coord, .BuiltIn, 13) // TessCoord
	out_pos := global_var(&b, .Output, v4)
	decorate(&b, out_pos, .BuiltIn, u32(BuiltIn.Position))
	out_cd := global_var(&b, .Output, cd_t)
	decorate(&b, out_cd, .BuiltIn, 3)
	tes_interface := make([dynamic]u32, context.temp_allocator)
	append(&tes_interface, te_pos, te_cd, coord, out_pos, out_cd)
	tcs_in, tcs_out, tes_in, tes_out: [32]u32
	for l in u32(0) ..< 32 {
		if locations & (1 << l) == 0 {continue}
		tcs_in[l] = global_var(&b, .Input, type_array(&b, v4, 32))
		decorate(&b, tcs_in[l], .Location, l)
		tcs_out[l] = global_var(&b, .Output, type_array(&b, v4, 3))
		decorate(&b, tcs_out[l], .Location, l)
		tes_in[l] = global_var(&b, .Input, type_array(&b, v4, 32))
		decorate(&b, tes_in[l], .Location, l)
		tes_out[l] = global_var(&b, .Output, v4)
		decorate(&b, tes_out[l], .Location, l)
		append(&tcs_interface, tcs_in[l], tcs_out[l])
		append(&tes_interface, tes_in[l], tes_out[l])
	}
	ft := type_get(&b, .TypeFunction, b.t_void)
	ci :: proc(b: ^Builder, v: i32) -> u32 {return const_i32(b, v)}

	// ---- tessellation control: pass the control point through, every level 1 ----
	tcs := id(&b)
	op0(&b, .Function, b.t_void, tcs, 0, ft)
	label(&b, id(&b))
	piv4 := type_ptr(&b, .Input, v4)
	pov4 := type_ptr(&b, .Output, v4)
	picd := type_ptr(&b, .Input, cd_t)
	pocd := type_ptr(&b, .Output, cd_t)
	inv := load(&b, i, invocation)
	store(&b, access(&b, pov4, tcs_pos, inv), load(&b, v4, access(&b, piv4, in_pos, inv)))
	store(&b, access(&b, pocd, tcs_cd, inv), load(&b, cd_t, access(&b, picd, in_cd, inv)))
	for l in u32(0) ..< 32 {
		if tcs_in[l] == 0 {continue}
		store(&b, access(&b, pov4, tcs_out[l], inv), load(&b, v4, access(&b, piv4, tcs_in[l], inv)))
	}
	pof := type_ptr(&b, .Output, f)
	one := const_f32(&b, 1)
	for k in u32(0) ..< 4 {store(&b, access(&b, pof, outer, const_u32(&b, k)), one)}
	for k in u32(0) ..< 2 {store(&b, access(&b, pof, inner, const_u32(&b, k)), one)}
	op0(&b, .Return)
	op0(&b, .FunctionEnd)

	// ---- tessellation evaluation: the four corners ----
	tes := id(&b)
	op0(&b, .Function, b.t_void, tes, 0, ft)
	label(&b, id(&b))
	edge: [3]u32 // squared edge lengths: [0] 12, [1] 20, [2] 01
	for k in 0 ..< 3 {
		p0 := load(&b, v4, access(&b, piv4, te_pos, ci(&b, i32((1 + k) % 3))))
		p1 := load(&b, v4, access(&b, piv4, te_pos, ci(&b, i32((2 + k) % 3))))
		dx := arith(&b, .FSub, f, extract(&b, f, p1, 0), extract(&b, f, p0, 0))
		dy := arith(&b, .FSub, f, extract(&b, f, p1, 1), extract(&b, f, p0, 1))
		edge[k] = arith(&b, .FAdd, f, arith(&b, .FMul, f, dx, dx), arith(&b, .FMul, f, dy, dy))
	}
	gt :: proc(b: ^Builder, x, y: u32) -> u32 {return op1(b, .FOrdGreaterThan, b.t_bool, x, y)}
	first := select(&b, i, op1(&b, .LogicalAnd, b.t_bool, gt(&b, edge[0], edge[1]), gt(&b, edge[0], edge[2])), ci(&b, 0),
		select(&b, i, gt(&b, edge[1], edge[2]), ci(&b, 1), ci(&b, 2)))
	vi: [3]u32
	vi[0] = first
	for k in 1 ..< 3 {
		n := op1(&b, .IAdd, i, first, ci(&b, i32(k)))
		vi[k] = select(&b, i, op1(&b, .SLessThan, b.t_bool, n, ci(&b, 3)), n, op1(&b, .ISub, i, n, ci(&b, 3)))
	}
	tc := load(&b, b.t_vec[3], coord)
	u := extract(&b, f, tc, 0)
	v := extract(&b, f, tc, 1)
	// A + u (B - A) + v (C - A) for a vec4
	corner4 :: proc(b: ^Builder, t: u32, a, c, d, u, v: u32) -> u32 {
		ab := op1(b, .VectorTimesScalar, t, arith(b, .FSub, t, c, a), u)
		ac := op1(b, .VectorTimesScalar, t, arith(b, .FSub, t, d, a), v)
		return arith(b, .FAdd, t, a, arith(b, .FAdd, t, ab, ac))
	}
	for l in u32(0) ..< 32 {
		if tes_in[l] == 0 {continue}
		a := load(&b, v4, access(&b, piv4, tes_in[l], vi[0]))
		c := load(&b, v4, access(&b, piv4, tes_in[l], vi[1]))
		d := load(&b, v4, access(&b, piv4, tes_in[l], vi[2]))
		store(&b, tes_out[l], corner4(&b, v4, a, c, d, u, v))
	}
	{
		a := load(&b, v4, access(&b, piv4, te_pos, vi[0]))
		c := load(&b, v4, access(&b, piv4, te_pos, vi[1]))
		d := load(&b, v4, access(&b, piv4, te_pos, vi[2]))
		store(&b, out_pos, corner4(&b, v4, a, c, d, u, v))
		pf := type_ptr(&b, .Input, f)
		po := type_ptr(&b, .Output, f)
		for k in u32(0) ..< SYS_CLIP_PLANES {
			ca := load(&b, f, access(&b, pf, te_cd, vi[0], const_u32(&b, k)))
			cc := load(&b, f, access(&b, pf, te_cd, vi[1], const_u32(&b, k)))
			cdd := load(&b, f, access(&b, pf, te_cd, vi[2], const_u32(&b, k)))
			ab := arith(&b, .FMul, f, arith(&b, .FSub, f, cc, ca), u)
			ac := arith(&b, .FMul, f, arith(&b, .FSub, f, cdd, ca), v)
			store(&b, access(&b, po, out_cd, const_u32(&b, k)), arith(&b, .FAdd, f, ca, arith(&b, .FAdd, f, ab, ac)))
		}
	}
	op0(&b, .Return)
	op0(&b, .FunctionEnd)

	ep := str_words("main")
	head := make([dynamic]u32, context.temp_allocator)
	append(&head, 1, tcs) // TessellationControl
	append(&head, ..ep[:])
	append(&head, ..tcs_interface[:])
	emitv(&b.entry_points, .EntryPoint, {}, head[:])
	head2 := make([dynamic]u32, context.temp_allocator)
	append(&head2, 2, tes) // TessellationEvaluation
	append(&head2, ..ep[:])
	append(&head2, ..tes_interface[:])
	emitv(&b.entry_points, .EntryPoint, {}, head2[:])
	emit(&b.exec_modes, .ExecutionMode, tcs, 26, 3) // OutputVertices 3
	emit(&b.exec_modes, .ExecutionMode, tes, 24) // Quads
	emit(&b.exec_modes, .ExecutionMode, tes, 1) // SpacingEqual
	emit(&b.exec_modes, .ExecutionMode, tes, 4) // VertexOrderCw
	words := builder_finish(&b, allocator)
	builder_destroy(&b)
	return words
}
