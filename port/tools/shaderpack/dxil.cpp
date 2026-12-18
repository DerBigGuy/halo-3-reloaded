// shaderpack --dxil: the shader pack of version 4, for Direct3D 12. The retail Xenos microcode of the given maps (and
// executable) translated by port/tools/xenos_spirv's HLSL backend (hlsl.cpp) and compiled to DXIL by DXC: the same
// shaders, keys, tables and helper set as version 3 (xenos.cpp), so the D3D12 device binds them as the Vulkan device
// binds version 3 (xenos.h, D3D12 section).
//
// Every shader is translated by both backends and the two Metas (interface, textures, vertex elements, constants,
// flags) must agree field for field; the HLSL modules must group the shaders exactly as the SPIR-V modules do, so the
// version 4 tables are version 3's. Each unique module compiles with
//   dxc -T <vs|ps|cs|ds|hs|gs>_6_0 -E main -HV 2021 -Gis -O3 -WX -Qstrip_debug -Qstrip_reflect
// (warnings are errors), the root signature alone with -T rootsig_1_1. DXC's internal validator validates and hashes
// (signs) every container; the build checks each one (DXBC, non-zero digest, DXIL / RTS0 / signature parts).
//
// File: the version 3 layout (port/shaders/shader_pack.h) with version 4 and a 116-byte header: the version 3 header,
// then module_format ('DXIL'), point_gs_module (the point-sprite GS D3D12 needs) and root_signature_module. Module
// table entries name DXIL containers (the spirv_size field holds the container size). Work files: --dxil-work DIR
// (default tmp/shaders-work/dxil): hlsl/<module>.hlsl, dxil/<module>.dxil and its DXC diagnostics dxil/<module>.log
// (-Fe; empty when clean), cache/<key>.dxil (keyed by the DXC version, flags, profile and source; --rebuild ignores
// it). DXC runs through dxil_spawn (spawn.cpp).
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

static const u32 DXIL_PACK_VERSION = 4;
static const u32 DXIL_HEADER_SIZE = 116;
static const u32 DXIL_FORMAT = 0x4C495844; // "DXIL" little-endian
static const char *const DXIL_DXC_FLAGS[7] = {"-HV", "2021", "-Gis", "-O3", "-WX", "-Qstrip_debug", "-Qstrip_reflect"};

static const u32 DXIL_PART_DXIL = 1;
static const u32 DXIL_PART_RTS0 = 2;
static const u32 DXIL_PART_PSV0 = 4;
static const u32 DXIL_PART_SIGNATURES = 8; // ISG1 / OSG1

namespace {

struct Dxil_Result {
    Array<u32> spirv;
    Str text;
    Str profile;
    xenos::Meta meta;
    Str error;
    isize spv_module;
    isize module;
};

struct Dxil_Pool {
    Microcode_Set *set;
    Array<Dxil_Result> results;
    isize next;
};

template <typename T> bool arr_eq(const Array<T> &a, const Array<T> &b) { return slice_equal(a.data, a.len, b.data, b.len); }

// The two backends' Metas: "" when equal, else what differs.
const char *dxil_meta_diff(const xenos::Meta &a, const xenos::Meta &b) {
    if (a.model != b.model) return "model";
    if (a.registers != b.registers) return "registers";
    if (a.labels != b.labels) return "labels";
    if (!arr_eq(a.textures, b.textures)) return "textures";
    if (a.vertex_elements != b.vertex_elements) return "vertex_elements";
    if (a.vs_outputs != b.vs_outputs) return "vs_outputs";
    if (a.ps_inputs != b.ps_inputs) return "ps_inputs";
    if (a.param_gen != b.param_gen) return "param_gen";
    if (a.color_outputs != b.color_outputs) return "color_outputs";
    if (a.depth_output != b.depth_output) return "depth_output";
    if (a.kills != b.kills) return "kills";
    if (a.memexport != b.memexport) return "memexport";
    if (!arr_eq(a.memexport_streams, b.memexport_streams)) return "memexport_streams";
    if (a.uses_bda != b.uses_bda) return "uses_bda";
    if (a.point_size != b.point_size) return "point_size";
    if (a.float_defs != b.float_defs) return "float_defs";
    if (!arr_eq(a.defs, b.defs)) return "defs";
    if (!arr_eq(a.elements, b.elements)) return "elements";
    return "";
}

void dxil_translate_worker(Dxil_Pool *pool) {
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= pool->results.len) return;
        Microcode_Shader *s = &pool->set->shaders[i];
        xenos::Stage stage = xenos_stage(s->stage);
        xenos::Guest_Grid mask = guest_grid(s);
        xenos::Result r = xenos::translate_shader(s->object.slice(), s->ucode.slice(), stage, xenos::ABI_VERSION, mask);
        xenos::HLSL_Result hr = xenos::translate_shader_hlsl(s->object.slice(), s->ucode.slice(), stage, mask);
        Dxil_Result &out = pool->results[i];
        out.spirv = r.words;
        out.text = hr.text;
        out.profile = str_clone(hr.profile);
        out.meta = hr.meta;
        if (r.error.n > 0) {
            out.error = afmt("SPIR-V: %s", r.error);
        } else if (hr.error.n > 0) {
            out.error = afmt("HLSL: %s", hr.error);
        } else {
            const char *d = dxil_meta_diff(r.meta, hr.meta);
            if (d[0]) out.error = afmt("the backends' metadata differ: %s", d);
        }
        temp_reset();
    }
}

struct Modules {
    Array<Dxil_Module> list;
    Map<u64, Array<isize>> by_hash;

    isize add(Str text, Str profile, Str entry, Str label) {
        u64 h = fnv64a(text.p, (size_t)text.n);
        if (Array<isize> *l = by_hash.find(h)) {
            for (isize mi : *l)
                if (str_eq(list[mi].text, text) && str_eq(list[mi].profile, profile)) return mi;
        }
        isize mi = list.len;
        Dxil_Module m = {};
        m.text = text;
        m.profile = profile;
        m.entry = entry;
        m.hash = h;
        m.label = label;
        list.push(m);
        by_hash[h].push(mi);
        return mi;
    }
};

void dxil_compile_module(Dxil_Compile_Pool *pool, isize i) {
    Dxil_Module *m = &pool->modules[i];
    if (pool->dxbc) {
        dxbc_compile_module(pool, i);
        return;
    }
    // the cache key: DXC's version, the flags, the profile, the entry point and the source, NUL-separated
    Buf key_text = {};
    key_text.str(pool->dxc_version);
    key_text.byte(0);
    for (int k = 0; k < 7; k++) {
        if (k) key_text.byte(' ');
        key_text.str(DXIL_DXC_FLAGS[k]);
    }
    key_text.byte(0);
    key_text.str(m->profile);
    key_text.byte(0);
    key_text.str(m->entry);
    key_text.byte(0);
    key_text.str(m->text);
    Xxh128 h = xxh3_128(key_text.b.data, (size_t)key_text.b.len);
    key_text.b.free_all();
    Str key = tfmt("%016x%016x", h.hi, h.lo);
    Str cache_path = tfmt("%s/cache/%s.dxil", pool->work, key);
    Str src = tfmt("%s/hlsl/%d.hlsl", pool->work, i);
    Str out = tfmt("%s/dxil/%d.dxil", pool->work, i);
    if (!write_file(src, m->text)) {
        m->error = S("cannot write the source");
        return;
    }
    if (!opts.rebuild) {
        Array<u8> data;
        if (read_entire_file(cache_path, &data)) {
            m->code = data.slice();
            m->cached = true;
            write_entire_file(out, data.data, data.len);
            return;
        }
    }
    Array<Str> cmd = {};
    cmd.push(opts.dxc);
    cmd.push(S("-T"));
    cmd.push(m->profile);
    cmd.push(S("-E"));
    cmd.push(m->entry);
    if (!str_eq(m->profile, "rootsig_1_1"))
        for (const char *f : DXIL_DXC_FLAGS) cmd.push(S(f));
    // diagnostics: DXC writes them to <i>.log (-Fe), not to its stdout / stderr (removed first: a crash before DXC
    // opens it must not leave an earlier build's)
    Str log = tfmt("%s/dxil/%d.log", pool->work, i);
    remove_file(log);
    cmd.push(S("-Fe"));
    cmd.push(log);
    cmd.push(S("-Fo"));
    cmd.push(out);
    cmd.push(src);
    Spawn_Result sr = dxil_spawn(cmd.slice());
    cmd.free_all();
    if (sr.err.n > 0) {
        m->error = str_clone(sr.err);
        return;
    }
    Array<u8> diagnostics = {};
    read_entire_file(log, &diagnostics); // absent if DXC never got to open it
    if (!sr.exited || sr.code != 0 || diagnostics.len > 0) {
        Str text = Str{(const char *)diagnostics.data, diagnostics.len};
        m->error = str_clone(str_to(text, tmin<isize>(text.n, 600)));
        if (m->error.n == 0) m->error = afmt("dxc failed without a diagnostic (exited %v, code %d)", sr.exited, sr.code);
        if (sr.exited && sr.code == 0) m->error = afmt("dxc printed diagnostics: %s", m->error);
        diagnostics.free_all();
        return;
    }
    diagnostics.free_all();
    Array<u8> data;
    if (!read_entire_file(out, &data)) {
        m->error = S("dxc wrote no output");
        return;
    }
    m->code = data.slice();
    write_entire_file(cache_path, data.data, data.len);
}

void dxil_compile_worker(Dxil_Compile_Pool *pool) {
    isize total = pool->modules.len;
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= total) return;
        dxil_compile_module(pool, i);
        temp_reset();
        isize d = atomic_add(&pool->done, (isize)1) + 1;
        if (opts.progress) {
            // GUI launchers read whole lines: no carriage-return counter here
            isize pct = 20 + (d * 75) / total;
            isize prev = atomic_load(&pool->last_pct);
            if (pct > prev && atomic_cas(&pool->last_pct, prev, pct)) {
                outfln("PROGRESS %d Compiling Direct3D %s shaders (%d / %d)...", pct, pool->dxbc ? "11" : "12", d, total);
                out_flush();
            }
        } else if (d % 100 == 0 || d == total) {
            outf("\rshaderpack --dxil: compiled %d / %d", d, total);
        }
    }
}

// The DXBC container of a DXIL module: magic, a non-zero validator digest (DXC's internal validator hashes what it
// validated: the "signature" the D3D12 runtime checks), its size, and its parts.
Str dxil_check_container(Dxil_Module *m) {
    Slice<u8> c = m->code;
    if (c.len < 32 || memcmp(c.data, "DXBC", 4) != 0) return S("not a DXBC container");
    bool digest = false;
    for (isize k = 4; k < 20; k++) if (c[k] != 0) digest = true;
    if (!digest) return S("no validator digest (unsigned)");
    if ((isize)le32_at(c.data + 24) != c.len) return S("container size mismatch");
    isize n = (isize)le32_at(c.data + 28);
    if (32 + 4 * n > c.len) return S("bad part table");
    for (isize k = 0; k < n; k++) {
        isize o = (isize)le32_at(c.data + 32 + 4 * k);
        if (o + 8 > c.len) return S("bad part offset");
        const u8 *p = c.data + o;
        if (!memcmp(p, "DXIL", 4)) m->parts |= DXIL_PART_DXIL;
        else if (!memcmp(p, "RTS0", 4)) m->parts |= DXIL_PART_RTS0;
        else if (!memcmp(p, "PSV0", 4)) m->parts |= DXIL_PART_PSV0;
        else if (!memcmp(p, "ISG1", 4) || !memcmp(p, "OSG1", 4)) m->parts |= DXIL_PART_SIGNATURES;
    }
    const u32 want = DXIL_PART_DXIL | DXIL_PART_RTS0 | DXIL_PART_PSV0;
    if (str_eq(m->profile, "rootsig_1_1")) {
        if ((m->parts & DXIL_PART_RTS0) == 0) return S("no root signature part");
    } else if ((m->parts & want) != want) {
        return S("missing DXIL / RTS0 / PSV0 part");
    }
    if (c.len % 4 != 0) return S("container size not a multiple of 4");
    return S("");
}

struct Compress_Pool {
    Slice<Dxil_Module> modules;
    isize next;
};

void compress_worker(Compress_Pool *pool) {
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= pool->modules.len) return;
        Dxil_Module *m = &pool->modules[i];
        m->compressed = compress9(m->code);
    }
}

} // namespace

// Translates every shader of the set with both backends, compiles the HLSL modules and writes the version 4 pack.
void dxil_build(Microcode_Set *mc, isize maps) {
    read_game_shaders(mc);
    isize n = mc->shaders.len;
    if (n == 0) fail("no retail shaders in the given maps");
    int jobs = tmax(opts.jobs, 1);
    i64 t0 = time_tick();
    Dxil_Pool pool = {};
    pool.set = mc;
    pool.results.resize(n);
    bool dxbc = opts.dxbc;
    const char *tag = dxbc ? "--dxbc" : "--dxil";
    if (dxbc) {
        Str e = dxbc_compiler_error();
        if (e.n > 0) fail("%s", e);
    }
    if (opts.progress) {
        outfln("PROGRESS 15 Translating Direct3D %s shaders...", dxbc ? "11" : "12");
        out_flush();
    }
    run_threads(jobs, dxil_translate_worker, &pool);
    i64 translate_time = time_tick() - t0;
    isize failed = 0;
    int by_model[6] = {};
    for (isize i = 0; i < n; i++) {
        Dxil_Result &r = pool.results[i];
        if (r.error.n > 0) {
            failed += 1;
            Microcode_Shader &s = mc->shaders[i];
            errfln("FAIL %016x %s %s: %s", s.hash, stage_name[s.stage], s.sources.len > 0 ? s.sources[0].name : S("?"), r.error);
            continue;
        }
        by_model[r.meta.model] += 1;
    }
    if (failed > 0) fail("%d of %d shaders did not translate (or the backends disagree); no pack written", failed, n);

    // modules: the translated shaders deduplicated by source, which must group them as the SPIR-V modules do
    Modules modules = {};
    Map<u64, Array<isize>> spv_index = {};
    Array<Slice<u8>> spv_codes = {};
    for (isize i = 0; i < n; i++) {
        Dxil_Result &r = pool.results[i];
        r.module = modules.add(r.text, r.profile, S("main"), afmt("%s %016x", r.profile, mc->shaders[i].hash));
        Slice<u8> code = Slice<u8>{(u8 *)r.spirv.data, r.spirv.len * 4};
        u64 hs = fnv64a(code.data, (size_t)code.len);
        r.spv_module = -1;
        if (Array<isize> *l = spv_index.find(hs)) {
            for (isize mi : *l)
                if (slice_equal(spv_codes[mi].data, spv_codes[mi].len, code.data, code.len)) r.spv_module = mi;
        }
        if (r.spv_module < 0) {
            r.spv_module = spv_codes.len;
            spv_codes.push(code);
            spv_index[hs].push(r.spv_module);
        }
        if (r.spv_module != r.module)
            fail("shader %016x: HLSL module %d, SPIR-V module %d (the backends group the shaders differently)", mc->shaders[i].hash,
                 r.module, r.spv_module);
    }
    isize translated = modules.list.len;
    isize tess_vs = modules.add(xenos::hlsl_helper_tess_vs(), S("vs_6_0"), S("main"), S("tessellation VS"));
    isize tess_hs = modules.add(xenos::hlsl_helper_tess_hs(), S("hs_6_0"), S("main"), S("tessellation HS"));
    Array<u32> rect_masks = {};
    for (Dxil_Result &r : pool.results) {
        if (r.meta.model != xenos::Model_Vertex) continue;
        if (!array_contains(rect_masks, r.meta.vs_outputs)) rect_masks.push(r.meta.vs_outputs);
    }
    tool_sort(rect_masks, [](const u32 &a, const u32 &b) { return a < b; });
    Buf rect_table = {};
    for (u32 mask : rect_masks) {
        Str text, err;
        if (!xenos::hlsl_helper_rect_gs(mask, &text, &err) || err.n > 0) fail("rectangle-list GS %08x: %s", mask, err);
        rect_table.put32(mask);
        rect_table.put32((u32)modules.add(text, S("gs_6_0"), S("main"), afmt("rectangle-list GS %08x", mask)));
    }
    isize point_gs = modules.add(xenos::hlsl_helper_point_gs(), S("gs_6_0"), S("main"), S("point-sprite GS"));
    // Direct3D 11 has no root signature
    isize root_sig = dxbc ? -1 : modules.add(xenos::hlsl_root_signature(), S("rootsig_1_1"), S("XE_ROOT_SIGNATURE"), S("root signature"));
    outfln("shaderpack %s: %d shaders translated by both backends in %s (metadata and module grouping agree): %d translated modules + %d helpers",
           tag, n, duration_str(translate_time), translated, modules.list.len - translated);
    for (Dxil_Result &r : pool.results) r.spirv.free_all();

    // compile
    Str work = opts.dxil_work;
    static const char *const subs[3] = {"hlsl", "dxil", "cache"};
    for (const char *sub : subs) {
        Str d = afmt("%s/%s", work, sub);
        if (!path_exists(d)) make_directory_all(d);
        if (!path_exists(d)) fail("cannot create %s", d);
    }
    Dxil_Compile_Pool cpool = {};
    cpool.modules = modules.list.slice();
    cpool.work = work;
    cpool.dxbc = dxbc;
    cpool.dxc_version = dxbc ? S("d3dcompiler_47") : tool_version(opts.dxc);
    i64 t1 = time_tick();
    run_threads(jobs, dxil_compile_worker, &cpool);
    outfln("");
    i64 compile_time = time_tick() - t1;
    isize cfailed = 0, cached = 0;
    Map<Str, isize> profiles = {};
    for (isize mi = 0; mi < modules.list.len; mi++) {
        Dxil_Module &m = modules.list[mi];
        if (m.error.n == 0) m.error = dxbc ? dxbc_check_container(m.code) : dxil_check_container(&m);
        if (m.error.n > 0) {
            cfailed += 1;
            errfln("COMPILE FAIL module %d (%s, %s, %s/hlsl/%d.hlsl): %s", mi, m.label, m.profile, work, mi, m.error);
            continue;
        }
        if (m.cached) cached += 1;
        profiles[m.profile] += 1;
    }
    outfln("shaderpack %s: %d / %d modules compiled clean by %s (%d from the cache) in %s on %d workers", tag,
           modules.list.len - cfailed, modules.list.len, dxbc ? S("d3dcompiler_47.dll") : opts.dxc, cached, duration_str(compile_time), jobs);
    if (cfailed > 0) fail("%d modules did not compile; no pack written", cfailed);

    // compress (zlib level 9, as version 3)
    Compress_Pool cp = {};
    cp.modules = modules.list.slice();
    run_threads(jobs, compress_worker, &cp);

    // the xenos table, by (hash_hi, hash_lo, stage), exactly as version 3
    Array<isize> order = xenos_table_order(mc);
    Strings st = {};
    intern(&st, S(""));
    Xenos_Tables t = {};
    for (isize i : order) xenos_table_row(&t, &st, &mc->shaders[i], &pool.results[i].meta, pool.results[i].module);
    st.data.align4();
    Buf module_table = {}, blob = {};
    u32 blob_off = 0;
    isize unique_raw = 0;
    for (Dxil_Module &m : modules.list) {
        module_table.put32(blob_off);
        module_table.put32((u32)m.compressed.len);
        module_table.put32((u32)m.code.len);
        module_table.put32(crc32(m.code.data, (size_t)m.code.len));
        u64 h = fnv64a(m.code.data, (size_t)m.code.len);
        module_table.put32((u32)h);
        module_table.put32((u32)(h >> 32));
        blob.bytes(m.compressed.data, m.compressed.len);
        blob_off += (u32)m.compressed.len;
        unique_raw += m.code.len;
    }
    Buf file = {};
    file.b.resize(DXIL_HEADER_SIZE);
    u32 module_offset = (u32)file.len();
    file.str(module_table.view());
    u32 xenos_offset = (u32)file.len();
    file.str(t.xtable.view());
    u32 texture_offset = (u32)file.len();
    file.str(t.textures.view());
    u32 element_offset = (u32)file.len();
    file.str(t.elements.view());
    u32 def_offset = (u32)file.len();
    file.str(t.defs.view());
    u32 stream_offset = (u32)file.len();
    file.str(t.streams.view());
    u32 rect_offset = (u32)file.len();
    file.str(rect_table.view());
    u32 string_offset = (u32)file.len();
    file.str(st.data.view());
    file.align4();
    u32 blob_offset = (u32)file.len();
    file.str(blob.view());
    Buf header = {};
    u32 hv[21] = {0x50533348, DXIL_PACK_VERSION, DXIL_HEADER_SIZE, (u32)file.len(), xenos::ABI_VERSION, (u32)modules.list.len,
                  module_offset, (u32)n, xenos_offset, t.ntex, texture_offset, t.nel, element_offset, t.ndef, def_offset,
                  t.nstream, stream_offset, (u32)st.data.len(), string_offset, (u32)blob.len(), blob_offset};
    for (u32 v : hv) header.put32(v);
    header.put32(crc32(file.b.data + DXIL_HEADER_SIZE, (size_t)(blob_offset - DXIL_HEADER_SIZE)));
    header.put32((u32)tess_vs);
    header.put32((u32)tess_hs);
    header.put32((u32)rect_masks.len);
    header.put32(rect_offset);
    header.put32(dxbc ? DXBC_FORMAT : DXIL_FORMAT);
    header.put32((u32)point_gs);
    header.put32((u32)root_sig); // -1: SHADER_PACK_NOT_FOUND
    if (header.len() != (isize)DXIL_HEADER_SIZE) fail("internal: version 4 header is %d bytes", header.len());
    memcpy(file.b.data, header.b.data, DXIL_HEADER_SIZE);
    if (!write_entire_file(opts.out, file.view())) fail("cannot write %s", opts.out);

    // readable manifests: the shaders (as version 3, + the DXC profile) and the modules
    Buf mb = {};
    mb.str("# microcode_fnv64\tstage\tmodel\tmodule\tflags\tparam_gen\tcolor_out\tvs_out\tps_in\ttextures\telements\tdefs\tmemexport_streams\tprofile\tsource\n");
    for (isize i : order) {
        Microcode_Shader *s = &mc->shaders[i];
        Dxil_Result &r = pool.results[i];
        xenos_manifest_row(&mb, s, &r.meta, r.module);
        sb_fmt(&mb, "\t%s\t%s\n", r.profile, s->sources.len > 0 ? s->sources[0].name : S(""));
    }
    write_file(afmt("%s.tsv", opts.out), mb.view());
    Buf mm = {};
    mm.str("# module\tprofile\thlsl_bytes\tdxil_bytes\tcompressed\tcached\tlabel\n");
    for (isize mi = 0; mi < modules.list.len; mi++) {
        Dxil_Module &m = modules.list[mi];
        sb_fmt(&mm, "%d\t%s\t%d\t%d\t%d\t%v\t%s\n", mi, m.profile, m.text.n, m.code.len, m.compressed.len, m.cached, m.label);
    }
    write_file(afmt("%s.modules.tsv", opts.out), mm.view());

    isize stages[2] = {};
    for (Microcode_Shader &s : mc->shaders) stages[tmin((int)s.stage, 1)] += 1;
    outfln("shaderpack %s: %d maps: %d unique retail shaders (vs %d, ps %d): vertex %d, tessellation evaluation (domain) %d, fragment %d, compute %d",
           tag, maps, n, stages[0], stages[1], by_model[0], by_model[2], by_model[4], by_model[5]);
    Array<Str> keys = {};
    profiles.each([&](const Str &k, const isize &) { keys.push(k); });
    tool_sort(keys);
    Buf pb = {};
    for (Str k : keys) sb_fmt(&pb, " %s %d", k, profiles.get(k));
    outfln("shaderpack %s: modules by profile:%s", tag, pb.view());
    outfln("shaderpack %s: %s: %d modules (%d translated + tess VS/HS + %d rectangle-list GS + point GS + root signature), DXIL %.1f MB, %.2f MB compressed; pack %.2f MB (version %d, ABI %d)",
           tag, opts.out, modules.list.len, translated, rect_masks.len, (double)unique_raw / 1e6, (double)blob.len() / 1e6,
           (double)file.len() / 1e6, DXIL_PACK_VERSION, xenos::ABI_VERSION);
    if (opts.progress) {
        outfln("PROGRESS 100 Shader pack ready");
        out_flush();
    }
}
