// port/tools/shaderpack: builds the PC shader pack of one or more retail Halo 3 .map files from their Xenos microcode.
//
//   shaderpack (--xenos | --dxil | --dxbc) [--maps mainmenu,010_jungle | --all] [options]
//     --xenos          the version 3 pack (xenos.cpp): every retail shader translated from its Xenos microcode to SPIR-V
//                      by port/tools/xenos_spirv (default --out tmp/shaders-work/halo3_shaders_xenos.pack)
//     --xenos-abi 5|6|7  select the Xenos SPIR-V ABI (default 5; 7: ABI 5 as Vulkan 1.2 SPIR-V 1.5 with storage
//                      buffers instead of device addresses, for devices without bufferDeviceAddress)
//     --xenos-modules DIR  with --xenos: also write every unique module as DIR/<module index>.spv (validation)
//     --no-opt         with --xenos: skip spirv-opt -O on the modules
//     --rect-tess      with --xenos: rectangle lists through tessellation (hosts without geometry shaders, MoltenVK)
//     --dxil           the version 4 pack for Direct3D 12 (dxil.cpp): every retail shader translated by
//                      port/tools/xenos_spirv's HLSL backend (checked against its SPIR-V translation) and compiled to
//                      DXIL by DXC ($DXC, default DXC_DEFAULT; default --out tmp/shaders-work/halo3_shaders_dxil.pack)
//     --dxbc           the same pack for Direct3D 11: the HLSL in shader model 5.0 form, compiled by d3dcompiler_47.dll
//                      (Windows only; module format DXBC; dxbc.cpp; default --out tmp/shaders-work/halo3_shaders_dxbc.pack)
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
//     shaders are, without building a pack (microcode.cpp)
#include "shaderpack.h"

// zlib (linked statically: port/build/container/Containerfile builds it for every host); its two functions this tool
// calls, declared here so no zlib header is needed (uLong is unsigned long, Z_OK 0)
extern "C" int compress2(unsigned char *dest, unsigned long *dest_len, const unsigned char *source, unsigned long source_len, int level);
extern "C" unsigned long compressBound(unsigned long source_len);

#define DXC_DEFAULT "/home/aaron/.local/bin/dxc"

const char *const stage_name[3] = {"vs", "ps", "cs"};
Options opts;
Str g_exe;

static Str arg_value(Slice<Str> args, isize *i) {
    if (*i + 1 >= args.len) fail("%s needs a value", args[*i]);
    *i += 1;
    return args[*i];
}

static int parse_jobs(Str s, Str what) {
    isize n = 0;
    if (!parse_int(s, &n) || n < 1) fail("bad %s", what);
    return (int)tmin<isize>(n, 32);
}

int tool_main(Slice<Str> argv) {
    g_exe = argv.len > 0 ? argv[0] : S("");
    opts = Options{};
    opts.maps_dir = S("local/h3disc/maps");
    opts.jobs = 8;
    opts.dxc = S(DXC_DEFAULT);
    opts.xenos_abi = xenos::ABI_VERSION;
    Str dxc_env = env_get("DXC");
    if (dxc_env.n > 0) opts.dxc = str_clone(dxc_env);
    Slice<Str> args = {argv.data + 1, argv.len - 1};
    for (isize i = 0; i < args.len; i++) {
        Str a = args[i];
        if (str_eq(a, "--maps")) {
            Array<Str> parts = str_split(arg_value(args, &i), ",");
            for (Str m : parts) if (m.n > 0) opts.maps.push(m);
            parts.free_all();
        } else if (str_eq(a, "--all")) {
            opts.all = true;
        } else if (str_eq(a, "--maps-dir")) {
            opts.maps_dir = arg_value(args, &i);
        } else if (str_eq(a, "--dlc-dir")) {
            opts.dlc_dir = arg_value(args, &i);
        } else if (str_eq(a, "--out")) {
            opts.out = arg_value(args, &i);
            opts.out_given = true;
        } else if (str_eq(a, "--xenos")) {
            opts.xenos = true;
        } else if (str_eq(a, "--xenos-abi")) {
            Str v = arg_value(args, &i);
            if (str_eq(v, "5")) opts.xenos_abi = xenos::ABI_VERSION;
            else if (str_eq(v, "6")) opts.xenos_abi = xenos::ABI_VERSION_BINDLESS;
            else if (str_eq(v, "7")) opts.xenos_abi = xenos::ABI_VERSION_VIEWS;
            else fail("--xenos-abi must be 5, 6 or 7");
            opts.xenos = true;
        } else if (str_eq(a, "--xenos-modules")) {
            opts.xenos_modules = arg_value(args, &i);
        } else if (str_eq(a, "--no-opt")) {
            opts.xenos_no_opt = true;
        } else if (str_eq(a, "--rect-tess")) {
            opts.xenos_rect_tess = true;
        } else if (str_eq(a, "--dxil")) {
            opts.dxil = true;
        } else if (str_eq(a, "--dxbc")) {
            opts.dxil = true;
            opts.dxbc = true;
        } else if (str_eq(a, "--dxil-work")) {
            opts.dxil_work = arg_value(args, &i);
        } else if (str_eq(a, "--progress")) {
            opts.progress = true;
        } else if (str_eq(a, "-j")) {
            opts.jobs = parse_jobs(arg_value(args, &i), S("-j"));
        } else if (str_eq(a, "--rebuild")) {
            opts.rebuild = true;
        } else if (str_eq(a, "--survey-microcode")) {
            opts.survey = true;
        } else if (str_eq(a, "--dump-microcode")) {
            opts.dump = arg_value(args, &i);
        } else if (str_eq(a, "--executable")) {
            opts.executable = arg_value(args, &i);
        } else if (str_eq(a, "--game")) {
            opts.game = arg_value(args, &i);
        } else if (str_has_prefix(a, "-j")) {
            opts.jobs = parse_jobs(str_from(a, 2), a);
        } else {
            fail("unknown argument %s (usage: shaderpack --xenos | --dxil | --dxbc [--maps a,b | --all] [--maps-dir D] [--dlc-dir D] [--out F] [-j N] [--executable F] [--game F] [--xenos-abi 5|6|7] [--progress])", a);
        }
    }
    if (opts.all == (opts.maps.len > 0)) fail("give either --maps a,b,... or --all");
    if (opts.xenos && opts.dxil) fail("give either --xenos or --dxil");
    if (!opts.xenos && !opts.dxil && !opts.survey && opts.dump.n == 0) fail("give --xenos, --dxil or --dxbc");

    // maps
    Array<Str> paths = {};
    if (opts.all) {
        Array<Dir_Entry> entries;
        if (!read_directory(opts.maps_dir, &entries)) fail("cannot list %s", opts.maps_dir);
        for (Dir_Entry &e : entries) if (str_has_suffix(e.name, ".map")) paths.push(afmt("%s/%s", opts.maps_dir, e.name));
        if (opts.dlc_dir.n > 0) {
            Array<Dir_Entry> dentries;
            if (read_directory(opts.dlc_dir, &dentries)) {
                for (Dir_Entry &de : dentries) {
                    Str dp = afmt("%s/%s", opts.dlc_dir, de.name);
                    Array<Dir_Entry> sentries;
                    if (str_has_suffix(de.name, ".map")) {
                        paths.push(dp);
                    } else if (read_directory(dp, &sentries)) {
                        for (Dir_Entry &se : sentries)
                            if (str_has_suffix(se.name, ".map")) paths.push(afmt("%s/%s", dp, se.name));
                    }
                }
            }
        }
        tool_sort(paths);
    } else {
        for (Str m : opts.maps) {
            Str p = m;
            if (!str_contains(p, "/")) p = afmt("%s/%s", opts.maps_dir, p);
            if (!str_has_suffix(p, ".map")) p = afmt("%s.map", p);
            paths.push(p);
        }
    }
    Microcode_Set mc = {};
    mc.keep_code = opts.xenos || opts.dxil;
    if (opts.xenos && !opts.out_given) opts.out = S("tmp/shaders-work/halo3_shaders_xenos.pack");
    if (opts.dxil && !opts.out_given)
        opts.out = opts.dxbc ? S("tmp/shaders-work/halo3_shaders_dxbc.pack") : S("tmp/shaders-work/halo3_shaders_dxil.pack");
    if (opts.dxil_work.n == 0) opts.dxil_work = opts.dxbc ? S("tmp/shaders-work/dxbc") : S("tmp/shaders-work/dxil");
    i64 start_maps = time_tick();
    for (isize pi = 0; pi < paths.len; pi++) {
        if (opts.progress && paths.len > 0) {
            isize pct = (pi * 15) / paths.len;
            outfln("PROGRESS %d Reading maps (%d / %d)...", pct, pi + 1, paths.len);
            out_flush();
        }
        Map_File m = {};
        if (!map_open(paths[pi], &m)) tool_exit(2);
        if (!map_read_microcode(&m, &mc)) tool_exit(2);
        m.b.free_all(); // everything kept is cloned
        temp_reset();
    }
    const char *tag = opts.xenos ? "--xenos" : "--dxil";
    if (mc.errors > 0 && (opts.xenos || opts.dxil))
        errfln("shaderpack %s: %d retail shader elements could not be read (left out)", tag, mc.errors);
    if (opts.executable.n > 0) {
        int n = 0;
        if (!microcode_read_executable(opts.executable, &mc, &n)) tool_exit(2);
        outfln("shaderpack: %s: %d embedded shader functions", opts.executable, n);
    }
    if (opts.survey) {
        microcode_survey(&mc);
        return 0;
    }
    if (opts.dump.n > 0) {
        microcode_dump(&mc, opts.dump);
        return 0;
    }
    outfln("shaderpack %s: read %d maps in %s", tag, paths.len, duration_str(time_tick() - start_maps));
    if (opts.xenos) {
        // version 3: the retail microcode itself, translated (xenos.cpp)
        xenos_build(&mc, paths.len);
    } else {
        // version 4: as version 3, through the HLSL backend and DXC (dxil.cpp)
        dxil_build(&mc, paths.len);
    }
    return 0;
}

bool write_file(Str path, Str text) { return write_entire_file(path, text); }

// ---- the pack ----

u32 intern(Strings *st, Str s) {
    if (u32 *o = st->offsets.find(s)) return *o;
    u32 o = (u32)st->data.len();
    st->data.str(s);
    st->data.byte(0);
    st->offsets.set(s, o);
    return o;
}

Str tool_version(Str tool) {
    Str cmd[2] = {tool, S("--version")};
    Process_Result r = process_run(Slice<Str>{cmd, 2}, true, -1);
    if (!r.started || !r.exited || r.exit_code != 0) fail("cannot run %s --version", tool);
    return str_concat(r.out, r.err_text);
}

Slice<u8> compress9(Slice<u8> data) {
    unsigned long bound = compressBound((unsigned long)data.len);
    u8 *out = (u8 *)mem_alloc(bound ? bound : 1);
    unsigned long out_len = bound;
    if (compress2(out, &out_len, data.data, (unsigned long)data.len, 9) != 0) fail("zlib compress2 failed");
    return Slice<u8>{out, (isize)out_len};
}
