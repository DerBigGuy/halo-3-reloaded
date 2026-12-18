// port/tools/shaderpack: builds the PC shader pack of one or more retail Halo 3 .map files from their Xenos microcode.
//
//   shaderpack (--xenos | --dxil | --dxbc) [--maps mainmenu,010_jungle | --all] [options]
//     --xenos          the version 3 pack (xenos.odin): every retail shader translated from its Xenos microcode to SPIR-V
//                      by port/tools/xenos_spirv (default --out tmp/shaders-work/halo3_shaders_xenos.pack)
//     --xenos-abi 5|6|7  select the Xenos SPIR-V ABI (default 5; 7: ABI 5 as Vulkan 1.2 SPIR-V 1.5 with storage
//                      buffers instead of device addresses, for devices without bufferDeviceAddress)
//     --xenos-modules DIR  with --xenos: also write every unique module as DIR/<module index>.spv (validation)
//     --no-opt         with --xenos: skip spirv-opt -O on the modules
//     --rect-tess      with --xenos: rectangle lists through tessellation (hosts without geometry shaders, MoltenVK)
//     --dxil           the version 4 pack for Direct3D 12 (dxil.odin): every retail shader translated by
//                      port/tools/xenos_spirv's HLSL backend (checked against its SPIR-V translation) and compiled to
//                      DXIL by DXC ($DXC, default DXC_DEFAULT; default --out tmp/shaders-work/halo3_shaders_dxil.pack)
//     --dxbc           the same pack for Direct3D 11: the HLSL in shader model 5.0 form, compiled by d3dcompiler_47.dll
//                      (Windows only; module format DXBC; dxbc.odin; default --out tmp/shaders-work/halo3_shaders_dxbc.pack)
//     --dxil-work DIR  with --dxil / --dxbc: sources, containers, compiler logs and the compile cache (default
//                      tmp/shaders-work/dxil or dxbc)
//     --rebuild        with --dxil / --dxbc: ignore the compile cache (results are still stored there)
//     --maps-dir DIR   retail maps (default local/h3disc/maps)
//     --dlc-dir DIR    with --all: also the .map files in DIR and in its subdirectories
//     --out FILE       the pack; FILE.tsv is a readable manifest
//     -j N             parallel workers (default 8, at most 32)
//     --game F         the PC game (default halo3.exe or halo3 next to shaderpack), for the shared shaders Title
//                      Update 2 added (microcode_read_game_executable)
//     --executable F   the retail executable image (PE, e.g. $HALO3_RETAIL_PE): its embedded D3D shader functions
//                      (CreateVertexShader / CreatePixelShader) get entries too
//     --progress       emit "PROGRESS <0..100> <message>" lines for GUI launchers
//   shaderpack --survey-microcode | --dump-microcode NAME [--maps a,b | --all] [--maps-dir DIR]: what the maps' retail
//     shaders are, without building a pack (microcode.odin)
package main

import "core:fmt"
import "core:os"
import "core:slice"
import "core:strconv"
import "core:strings"
import "core:time"
import xenos "../xenos_spirv"

DXC_DEFAULT :: "/home/aaron/.local/bin/dxc"

Stage :: enum u8 {
	VS = 0,
	PS = 1,
	CS = 2,
}
stage_name := [Stage]string {
	.VS = "vs",
	.PS = "ps",
	.CS = "cs",
}

Options :: struct {
	maps:      [dynamic]string,
	all:       bool,
	maps_dir:  string,
	dlc_dir:   string,
	out:       string,
	jobs:      int,
	rebuild:   bool,
	survey:    bool,
	dump:      string,
	executable: string,
	game:      string, // --game: the PC game whose own shader functions are read too (default: next to this tool)
	dxc:       string,
	xenos:     bool, // --xenos: the version 3 pack from the retail microcode (xenos.odin)
	xenos_abi: u32, // --xenos-abi 5|6|7
	xenos_modules: string, // --xenos-modules DIR: also write each unique module as DIR/<index>.spv (spirv-val)
	xenos_no_opt: bool, // --no-opt: skip spirv-opt -O on --xenos modules
	xenos_rect_tess: bool, // --rect-tess: rectangle lists through tessellation (hosts without geometry shaders, MoltenVK)
	dxil:      bool, // --dxil: the version 4 pack, the retail microcode translated to HLSL and compiled to DXIL (dxil.odin)
	dxil_work: string, // --dxil-work DIR
	dxbc:      bool, // --dxbc: the Direct3D 11 pack, as --dxil compiled to shader model 5.0 DXBC (dxbc.odin)
	out_given: bool,
	progress:  bool, // --progress: emit "PROGRESS <0..100> <message>" lines for GUI launchers
}

opts: Options

fail :: proc(msg: string, args: ..any) -> ! {
	fmt.eprint("shaderpack: ")
	fmt.eprintfln(msg, ..args)
	os.exit(2)
}

main :: proc() {
	opts = Options{maps_dir = "local/h3disc/maps", jobs = 8, dxc = DXC_DEFAULT, xenos_abi = xenos.ABI_VERSION}
	if dxc_env := os.get_env("DXC", context.allocator); dxc_env != "" {opts.dxc = dxc_env}
	args := os.args[1:]
	for i := 0; i < len(args); i += 1 {
		a := args[i]
		value :: proc(args: []string, i: ^int) -> string {
			if i^ + 1 >= len(args) {fail("%s needs a value", args[i^])}
			i^ += 1
			return args[i^]
		}
		switch a {
		case "--maps": for m in strings.split(value(args, &i), ",") {if m != "" {append(&opts.maps, m)}}
		case "--all": opts.all = true
		case "--maps-dir": opts.maps_dir = value(args, &i)
		case "--dlc-dir": opts.dlc_dir = value(args, &i)
		case "--out": opts.out = value(args, &i); opts.out_given = true
		case "--xenos": opts.xenos = true
		case "--xenos-abi":
			switch value(args, &i) {
			case "5": opts.xenos_abi = xenos.ABI_VERSION
			case "6": opts.xenos_abi = xenos.ABI_VERSION_BINDLESS
			case "7": opts.xenos_abi = xenos.ABI_VERSION_VIEWS
			case: fail("--xenos-abi must be 5, 6 or 7")
			}
			opts.xenos = true
		case "--xenos-modules": opts.xenos_modules = value(args, &i)
		case "--no-opt": opts.xenos_no_opt = true
		case "--rect-tess": opts.xenos_rect_tess = true
		case "--dxil": opts.dxil = true
		case "--dxbc": opts.dxil = true; opts.dxbc = true
		case "--dxil-work": opts.dxil_work = value(args, &i)
		case "--progress": opts.progress = true
		case "-j":
			n, ok := strconv.parse_int(value(args, &i))
			if !ok || n < 1 {fail("bad -j")}
			opts.jobs = min(n, 32)
		case "--rebuild": opts.rebuild = true
		case "--survey-microcode": opts.survey = true
		case "--dump-microcode": opts.dump = value(args, &i)
		case "--executable": opts.executable = value(args, &i)
		case "--game": opts.game = value(args, &i)
		case:
			if strings.has_prefix(a, "-j") {
				n, ok := strconv.parse_int(a[2:])
				if !ok || n < 1 {fail("bad %s", a)}
				opts.jobs = min(n, 32)
			} else {
				fail("unknown argument %s (usage: shaderpack --xenos | --dxil | --dxbc [--maps a,b | --all] [--maps-dir D] [--dlc-dir D] [--out F] [-j N] [--executable F] [--game F] [--xenos-abi 5|6|7] [--progress])", a)
			}
		}
	}
	if opts.all == (len(opts.maps) > 0) {fail("give either --maps a,b,... or --all")}
	if opts.xenos && opts.dxil {fail("give either --xenos or --dxil")}
	if !opts.xenos && !opts.dxil && !opts.survey && opts.dump == "" {fail("give --xenos, --dxil or --dxbc")}

	// maps
	paths: [dynamic]string
	if opts.all {
		entries, err := os.read_directory_by_path(opts.maps_dir, -1, context.allocator)
		if err != nil {fail("cannot list %s", opts.maps_dir)}
		for e in entries {if strings.has_suffix(e.name, ".map") {append(&paths, strings.concatenate({opts.maps_dir, "/", e.name}))}}
		if opts.dlc_dir != "" {
			if dentries, derr := os.read_directory_by_path(opts.dlc_dir, -1, context.allocator); derr == nil {
				for de in dentries {
					dp := strings.concatenate({opts.dlc_dir, "/", de.name})
					if strings.has_suffix(de.name, ".map") {
						append(&paths, dp)
					} else if sentries, serr := os.read_directory_by_path(dp, -1, context.allocator); serr == nil {
						for se in sentries {
							if strings.has_suffix(se.name, ".map") {
								append(&paths, strings.concatenate({dp, "/", se.name}))
							}
						}
					}
				}
			}
		}
		slice.sort(paths[:])
	} else {
		for m in opts.maps {
			p := m
			if !strings.contains(p, "/") {p = strings.concatenate({opts.maps_dir, "/", p})}
			if !strings.has_suffix(p, ".map") {p = strings.concatenate({p, ".map"})}
			append(&paths, p)
		}
	}
	mc: Microcode_Set
	mc.keep_code = opts.xenos || opts.dxil
	if opts.xenos && !opts.out_given {opts.out = "tmp/shaders-work/halo3_shaders_xenos.pack"}
	if opts.dxil && !opts.out_given {opts.out = opts.dxbc ? "tmp/shaders-work/halo3_shaders_dxbc.pack" : "tmp/shaders-work/halo3_shaders_dxil.pack"}
	if opts.dxil_work == "" {opts.dxil_work = opts.dxbc ? "tmp/shaders-work/dxbc" : "tmp/shaders-work/dxil"}
	start_maps := time.now()
	for p, pi in paths {
		if opts.progress && len(paths) > 0 {
			pct := (pi * 15) / len(paths)
			fmt.printfln("PROGRESS %d Reading maps (%d / %d)...", pct, pi + 1, len(paths))
			os.flush(os.stdout)
		}
		m, ok := map_open(p)
		if !ok {os.exit(2)}
		if !map_read_microcode(&m, &mc) {os.exit(2)}
		delete(m.b) // everything kept is cloned
	}
	tag := opts.xenos ? "--xenos" : "--dxil"
	if mc.errors > 0 && (opts.xenos || opts.dxil) {fmt.eprintfln("shaderpack %s: %d retail shader elements could not be read (left out)", tag, mc.errors)}
	if opts.executable != "" {
		n, ok := microcode_read_executable(opts.executable, &mc)
		if !ok {os.exit(2)}
		fmt.printfln("shaderpack: %s: %d embedded shader functions", opts.executable, n)
	}
	if opts.survey {microcode_survey(&mc); return}
	if opts.dump != "" {microcode_dump(&mc, opts.dump); return}
	fmt.printfln("shaderpack %s: read %d maps in %v", tag, len(paths), time.since(start_maps))
	if opts.xenos {
		// version 3: the retail microcode itself, translated (xenos.odin)
		xenos_build(&mc, len(paths))
	} else {
		// version 4: as version 3, through the HLSL backend and DXC (dxil.odin)
		dxil_build(&mc, len(paths))
	}
}

write_file :: proc(path: string, text: string) -> bool {
	return os.write_entire_file(path, transmute([]u8)text) == nil
}

// ---- the pack ----

Strings :: struct {
	data:    [dynamic]u8,
	offsets: map[string]u32,
}

intern :: proc(st: ^Strings, s: string) -> u32 {
	if o, ok := st.offsets[s]; ok {return o}
	o := u32(len(st.data))
	append(&st.data, ..transmute([]u8)s)
	append(&st.data, 0)
	st.offsets[s] = o
	return o
}

put32 :: proc(b: ^[dynamic]u8, v: u32) {append(b, u8(v), u8(v >> 8), u8(v >> 16), u8(v >> 24))}
put16 :: proc(b: ^[dynamic]u8, v: u16) {append(b, u8(v), u8(v >> 8))}
align4 :: proc(b: ^[dynamic]u8) {for len(b) % 4 != 0 {append(b, 0)}}

// a tool's `--version` output (stdout then stderr), part of the --dxil compile cache key
tool_version :: proc(tool: string) -> string {
	state, stdout, stderr, err := os.process_exec(os.Process_Desc{command = {tool, "--version"}}, context.temp_allocator)
	if err != nil || !state.exited || state.exit_code != 0 {fail("cannot run %s --version", tool)}
	return strings.clone(strings.concatenate({string(stdout), string(stderr)}, context.temp_allocator))
}
