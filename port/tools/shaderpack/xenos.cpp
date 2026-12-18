// shaderpack --xenos: the shader pack of version 3, translated ahead of time from the retail Xenos microcode itself
// (port/tools/xenos_spirv, the AOT Xenos microcode -> Vulkan 1.3 SPIR-V translator) instead of compiled from Bungie's
// DX11 HLSL with DXC (version 2, a builder this tool no longer has). No HLSL tree or DXC: every unique retail vertex and
// pixel shader of the given maps (and the executable's embedded D3D shader functions with --executable) becomes one
// SPIR-V module that reads the Xbox register files directly through the universal pipeline layout of
// port/shaders/xenos_spirv_abi.h, so the pack has no gathers, cbuffer tables or sampler maps: only the microcode table
// (stage, FNV-1a 64 of the physical microcode, the key port_vk_shader_register computes) -> module + what the device
// needs to bind it (port/shaders/shader_pack.h, "version 3").
//
// File (little-endian, tables 4-byte aligned): header (s_shader_pack_file_header_v3) | module table (as version 2) |
// xenos table (sorted by hash_hi, hash_lo, stage) | texture uses | vertex elements | literal constants | memexport
// stream registers | rectangle-list geometry shaders (vertex shader output mask, module) | ABI 6 module metadata,
// entry overlays and descriptor keys (ABI 6 only) | string table | blob (one zlib stream per unique module).
#define TOOL_LIBRARY // shaderpack's entry point is in main.cpp
#include "shaderpack.h"

static const u32 XENOS_PACK_VERSION = 3;
static const u32 XENOS_HEADER_SIZE = 104;
static const u32 XENOS_HEADER_SIZE_ABI6 = 128;

static Slice<u8> words_bytes(Slice<u32> w) { return Slice<u8>{(u8 *)w.data, w.len * 4}; }
static Slice<u8> sl(const Array<u8> &a) { return a.slice(); }

struct Xenos_Result {
    Array<u32> words;
    xenos::Meta meta;
    Str error;
    isize module;
};

struct Xenos_Pool {
    Microcode_Set *set;
    Array<Xenos_Result> results;
    isize next;
    isize done;
    isize last_pct;
};

// a progress line when pct passed the last one printed
static void progress_step(isize *last_pct, isize pct, const char *what, isize done, isize total) {
    isize prev = atomic_load(last_pct);
    if (pct > prev && atomic_cas(last_pct, prev, pct)) {
        outfln("PROGRESS %d %s (%d / %d)...", pct, what, done, total);
        out_flush();
    }
}

static void xenos_worker(Xenos_Pool *pool) {
    isize total = pool->results.len;
    // Keep one copy of identical bytecode per worker during translation. The
    // launcher uses one worker, so duplicates never accumulate across maps.
    // Metadata stays per shader; add_module still compares descriptor keys.
    Map<u64, Array<u32>> shared_words = {};
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= total) break;
        Microcode_Shader *s = &pool->set->shaders[i];
        xenos::Result r = xenos::translate_shader(s->object.slice(), s->ucode.slice(), xenos_stage(s->stage), opts.xenos_abi, guest_grid(s));
        if (r.error.n == 0 && r.words.len != 0) {
            u64 key = fnv64a(r.words.data, (size_t)r.words.len * 4);
            Array<u32> *prior = shared_words.find(key);
            if (!prior) {
                shared_words.set(key, r.words);
            } else if (slice_equal(prior->data, prior->len, r.words.data, r.words.len)) {
                r.words.free_all();
                r.words = *prior;
            }
        }
        Xenos_Result &out = pool->results[i];
        out.words = r.words;
        out.meta = r.meta;
        out.error = r.error.n > 0 ? str_clone(r.error) : Str{};
        if (opts.progress && total > 0) {
            isize done = atomic_add(&pool->done, (isize)1) + 1;
            progress_step(&pool->last_pct, 15 + (done * 45) / total, "Translating Vulkan shaders", done, total);
        }
        temp_reset();
    }
    shared_words.free_all();
}

static void union_module_reads(xenos::Module_Meta *a, const xenos::Module_Meta &b) {
    for (int i = 0; i < 8; i++) a->direct_float_mask[i] |= b.direct_float_mask[i];
    if (b.relative_hi_exclusive != 0) {
        a->relative_lo = a->relative_hi_exclusive == 0 ? b.relative_lo : tmin(a->relative_lo, b.relative_lo);
        a->relative_hi_exclusive = tmax(a->relative_hi_exclusive, b.relative_hi_exclusive);
    }
    for (int i = 0; i < 8; i++) a->bool_mask[i] |= b.bool_mask[i];
    a->loop_mask |= b.loop_mask;
    a->system_rows |= b.system_rows;
    for (int i = 0; i < 3; i++) a->fetch_rows[i] |= b.fetch_rows[i];
    for (int i = 0; i < 4; i++) a->vertex_fetch_rows[i] |= b.vertex_fetch_rows[i];
}

static void put_module_meta(Buf *table, const xenos::Module_Meta &meta) {
    for (u32 mask : meta.direct_float_mask) table->put32(mask);
    table->put16(meta.relative_lo);
    table->put16(meta.relative_hi_exclusive);
    for (u32 mask : meta.bool_mask) table->put32(mask);
    table->put32(meta.loop_mask);
    table->put32(meta.system_rows);
    for (u32 mask : meta.fetch_rows) table->put32(mask);
    for (u32 mask : meta.vertex_fetch_rows) table->put32(mask);
    table->put32(meta.first_image_key);
    table->put32(meta.first_sampler_key);
    table->put16(meta.image_count);
    table->put16(meta.sampler_count);
    table->put32(meta.reserved_zero);
}

// Title Update 2's shared shaders 8 and 9 (a matchmaking lobby's rank badges) are only in the PC game, not in the
// retail PE: --game, or the game next to this tool.
void read_game_shaders(Microcode_Set *mc) {
    Str path = opts.game;
    if (path.n == 0) {
        Str dir = path_dir(g_exe);
        static const char *const names[2] = {"halo3.exe", "halo3"};
        for (const char *name : names) {
            Str p = str_eq(dir, ".") ? S(name) : afmt("%s/%s", dir, name);
            if (path_exists(p)) {
                path = p;
                break;
            }
        }
    }
    if (path.n == 0) {
        errfln("shaderpack: no game (halo3.exe) next to shaderpack: Title Update 2's shared shaders are left out");
        return;
    }
    int n = 0;
    if (microcode_read_game_executable(path, mc, &n)) outfln("shaderpack: %s: %d shader functions only the game has", path, n);
}

Array<isize> xenos_table_order(Microcode_Set *mc) {
    Array<isize> order = {};
    for (isize i = 0; i < mc->shaders.len; i++) order.push(i);
    tool_sort(order, [mc](const isize &a, const isize &b) {
        Microcode_Shader &x = mc->shaders[a], &y = mc->shaders[b];
        if (x.hash >> 32 != y.hash >> 32) return x.hash >> 32 < y.hash >> 32;
        if ((u32)x.hash != (u32)y.hash) return (u32)x.hash < (u32)y.hash;
        return x.stage < y.stage;
    });
    return order;
}

void xenos_table_row(Xenos_Tables *t, Strings *st, Microcode_Shader *s, xenos::Meta *m, isize module) {
    u32 flags = 0;
    if (m->kills) flags |= XENOS_FLAG_KILLS;
    if (m->memexport) flags |= XENOS_FLAG_MEMEXPORT;
    if (m->depth_output) flags |= XENOS_FLAG_DEPTH;
    if (m->labels) flags |= XENOS_FLAG_LABELS;
    if (m->point_size) flags |= XENOS_FLAG_POINT_SIZE;
    if (m->uses_bda) flags |= XENOS_FLAG_BDA;
    if (s->stage == PS) flags |= XENOS_FLAG_GUEST_GRID_MASK | XENOS_FLAG_DISPLAY_GRID_MASK;
    Buf &x = t->xtable;
    x.put32((u32)s->hash);
    x.put32((u32)(s->hash >> 32));
    x.put32((u32)module);
    x.byte((u8)s->stage);
    x.byte((u8)m->model);
    x.byte(m->param_gen < 0 ? 0xff : (u8)m->param_gen);
    x.byte((u8)m->color_outputs);
    x.put32(flags);
    x.put32(m->vs_outputs);
    x.put32(m->ps_inputs);
    x.put32((u32)s->size);
    x.put32(intern(st, s->sources.len > 0 ? s->sources[0].name : S("")));
    x.put32(t->ntex);
    x.put16((u16)m->textures.len);
    x.put16((u16)m->elements.len);
    x.put32(t->nel);
    x.put32(t->ndef);
    x.put16((u16)m->defs.len);
    x.put16((u16)m->memexport_streams.len);
    x.put32(t->nstream);
    for (xenos::Texture_Use &u : m->textures) {
        u8 row[4] = {(u8)u.fetch, (u8)u.dim, (u8)u.sampler, 0};
        t->textures.bytes(row, 4);
        t->ntex += 1;
    }
    for (xenos::Vertex_Element &e : m->elements) {
        u8 row[4] = {(u8)e.usage, (u8)e.index, (u8)e.group, 0};
        t->elements.bytes(row, 4);
        t->nel += 1;
    }
    for (xenos::Float_Def &d : m->defs) {
        t->defs.put32(d.reg);
        for (u32 v : d.value) t->defs.put32(v);
        t->ndef += 1;
    }
    for (u32 reg : m->memexport_streams) {
        t->streams.put32(reg);
        t->nstream += 1;
    }
}

void xenos_manifest_row(Buf *mb, Microcode_Shader *s, xenos::Meta *m, isize module) {
    static const char *const models[6] = {"vertex", "", "tess_eval", "", "fragment", "compute"};
    static const char *const dim_names[4] = {"2d", "3d", "cube", "stacked"};
    sb_fmt(mb, "%016x\t%s\t%s\t%d\t", s->hash, stage_name[s->stage], models[m->model], module);
    sb_fmt(mb, "%s%s%s%s%s\t%d\t%x\t%x\t%x\t", m->kills ? "k" : "", m->memexport ? "m" : "", m->depth_output ? "d" : "",
           m->labels ? "l" : "", m->point_size ? "p" : "", m->param_gen, m->color_outputs, m->vs_outputs, m->ps_inputs);
    for (isize k = 0; k < m->textures.len; k++) {
        xenos::Texture_Use &u = m->textures[k];
        sb_fmt(mb, "%stf%d:%s/%d", k > 0 ? "," : "", u.fetch, dim_names[u.dim & 3], u.sampler);
    }
    mb->str("\t");
    for (isize k = 0; k < m->elements.len; k++) {
        xenos::Vertex_Element &e = m->elements[k];
        sb_fmt(mb, "%s%s%d", k > 0 ? "," : "", xenos::decl_usage_name(e.usage), e.index);
    }
    sb_fmt(mb, "\t%d\t", m->defs.len);
    for (isize k = 0; k < m->memexport_streams.len; k++) sb_fmt(mb, "%sc%d", k > 0 ? "," : "", m->memexport_streams[k]);
}

// ---- the version 3 build ----

namespace {

struct Module {
    Slice<u8> code;
    u64 hash;
    Slice<u8> compressed;
    xenos::Module_Meta meta;
    Slice<u32> image_keys;
    Slice<u32> sampler_keys;
};

struct Modules {
    Array<Module> list;
    Map<u64, Array<isize>> by_hash;

    isize add(Slice<u32> words, const xenos::Module_Meta &meta = {}, Slice<u32> image_keys = {}, Slice<u32> sampler_keys = {}) {
        Slice<u8> code = words_bytes(words);
        u64 h = fnv64a(code.data, (size_t)code.len);
        if (Array<isize> *l = by_hash.find(h)) {
            for (isize mi : *l) {
                Module &m = list[mi];
                if (slice_equal(m.code.data, m.code.len, code.data, code.len) &&
                    slice_equal(m.image_keys.data, m.image_keys.len, image_keys.data, image_keys.len) &&
                    slice_equal(m.sampler_keys.data, m.sampler_keys.len, sampler_keys.data, sampler_keys.len)) {
                    union_module_reads(&m.meta, meta);
                    return mi;
                }
            }
        }
        isize mi = list.len;
        Module m = {};
        m.code = code;
        m.hash = h;
        m.meta = meta;
        m.image_keys = image_keys;
        m.sampler_keys = sampler_keys;
        list.push(m);
        by_hash[h].push(mi);
        return mi;
    }
};

struct Opt_Pool {
    Slice<Module> modules;
    Str dir;
    Str tool;
    Str target_env;
    isize next;
    isize done;
    isize last_pct;
    isize failed;
    i64 pre_sz;
    i64 post_sz;
};

void opt_worker(Opt_Pool *pool) {
    isize total = pool->modules.len;
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= total) return;
        Module *m = &pool->modules[i];
        Str in_path = tfmt("%s/%d.in.spv", pool->dir, i);
        Str out_path = tfmt("%s/%d.out.spv", pool->dir, i);
        if (!write_entire_file(in_path, m->code.data, m->code.len)) {
            errfln("spirv-opt: cannot write %s", in_path);
            atomic_add(&pool->failed, (isize)1);
            temp_reset();
            continue;
        }
        Str cmd[6] = {pool->tool, pool->target_env, S("-O"), in_path, S("-o"), out_path};
        Spawn_Result sr = dxil_spawn(Slice<Str>{cmd, 6});
        remove_file(in_path);
        if (!sr.exited || sr.code != 0 || sr.err.n > 0) {
            errfln("spirv-opt failed on module %d (exited=%v code=%d err=%s)", i, sr.exited, sr.code, sr.err);
            remove_file(out_path);
            atomic_add(&pool->failed, (isize)1);
            temp_reset();
            continue;
        }
        Array<u8> opt_data;
        bool read_ok = read_entire_file(out_path, &opt_data);
        remove_file(out_path);
        if (!read_ok || opt_data.len == 0) {
            errfln("spirv-opt: cannot read %s", out_path);
            atomic_add(&pool->failed, (isize)1);
            temp_reset();
            continue;
        }
        atomic_add(&pool->pre_sz, (i64)m->code.len);
        atomic_add(&pool->post_sz, (i64)opt_data.len);
        m->code = opt_data.slice();
        m->hash = fnv64a(opt_data.data, (size_t)opt_data.len);
        if (opts.progress && total > 0) {
            isize done = atomic_add(&pool->done, (isize)1) + 1;
            progress_step(&pool->last_pct, 60 + (done * 20) / total, "Optimizing shaders", done, total);
        }
        temp_reset();
    }
}

struct Compress_Pool {
    Slice<Module> modules;
    isize next;
    isize done;
    isize base_pct;
    isize span_pct;
    isize last_pct;
};

void compress_worker(Compress_Pool *pool) {
    isize total = pool->modules.len;
    for (;;) {
        isize i = atomic_add(&pool->next, (isize)1);
        if (i >= total) return;
        Module *m = &pool->modules[i];
        m->compressed = compress9(m->code);
        if (opts.progress && total > 0) {
            isize done = atomic_add(&pool->done, (isize)1) + 1;
            progress_step(&pool->last_pct, pool->base_pct + (done * pool->span_pct) / total, "Compressing shaders", done, total);
        }
    }
}

} // namespace

// Translates every shader of the set and writes the version 3 pack to opts.out (+ .tsv manifest).
void xenos_build(Microcode_Set *mc, isize maps) {
    if (opts.progress) {
        outfln("PROGRESS 15 Reading shared shaders...");
        out_flush();
    }
    read_game_shaders(mc);
    isize n = mc->shaders.len;
    if (n == 0) fail("no retail shaders in the given maps");
    bool abi6 = opts.xenos_abi == xenos::ABI_VERSION_BINDLESS;
    // ABI 7 targets Vulkan 1.2: SPIR-V 1.5 for every module, the helpers included
    u32 spirv_version = opts.xenos_abi == xenos::ABI_VERSION_VIEWS ? xenos::SPIRV_VERSION_1_5 : xenos::SPIRV_VERSION_1_6;
    Str target_env = opts.xenos_abi == xenos::ABI_VERSION_VIEWS ? S("--target-env=vulkan1.2") : S("--target-env=vulkan1.3");
    int jobs = tmax(opts.jobs, 1);
    i64 t0 = time_tick();
    Xenos_Pool pool = {};
    pool.set = mc;
    pool.results.resize(n);
    pool.last_pct = 14;
    run_threads(jobs, xenos_worker, &pool);
    i64 translate_time = time_tick() - t0;
    isize failed = 0;
    int by_model[6] = {};
    for (isize i = 0; i < n; i++) {
        Xenos_Result &r = pool.results[i];
        if (r.error.n > 0) {
            failed += 1;
            Microcode_Shader &s = mc->shaders[i];
            errfln("FAIL %016x %s %s: %s", s.hash, stage_name[s.stage], s.sources.len > 0 ? s.sources[0].name : S("?"), r.error);
            continue;
        }
        by_model[r.meta.model] += 1;
    }
    if (failed > 0) fail("%d of %d shaders did not translate; no pack written", failed, n);

    // modules: the translated shaders (deduplicated by content), then the tessellation helpers
    Modules modules = {};
    isize raw_total = 0;
    for (Xenos_Result &r : pool.results) {
        r.module = modules.add(r.words.slice(), r.meta.module_meta, r.meta.image_keys.slice(), r.meta.sampler_keys.slice());
        raw_total += r.words.len * 4;
    }
    xenos::Module_Meta tess_vs_meta = {};
    Array<u32> tess_vs_words = xenos::helper_tess_vs(abi6 ? &tess_vs_meta : nullptr, spirv_version);
    isize tess_vs = modules.add(tess_vs_words.slice(), tess_vs_meta);
    Array<u32> tess_tcs_words = xenos::helper_tess_tcs(spirv_version);
    isize tess_tcs = modules.add(tess_tcs_words.slice());
    // rectangle-list geometry shaders, one per distinct vertex shader output set (sorted)
    Array<u32> rect_masks = {};
    for (Xenos_Result &r : pool.results) {
        if (r.meta.model != xenos::Model_Vertex) continue;
        if (!array_contains(rect_masks, r.meta.vs_outputs)) rect_masks.push(r.meta.vs_outputs);
    }
    tool_sort(rect_masks, [](const u32 &a, const u32 &b) { return a < b; });
    Buf rect_table = {};
    for (u32 mask : rect_masks) {
        rect_table.put32(mask);
        Array<u32> rect_words = opts.xenos_rect_tess ? xenos::helper_rect_tess(mask, spirv_version) : xenos::helper_rect_gs(mask, spirv_version);
        rect_table.put32((u32)modules.add(rect_words.slice()));
    }

    // optimize unique SPIR-V modules offline with spirv-opt --target-env=vulkan1.3 -O (vulkan1.2 for ABI 7; preserving
    // SpecId 0 and module indices)
    bool did_opt = false;
    if (!opts.xenos_no_opt) {
        Str spirv_opt = {};
#if defined(_WIN32)
        Str opt_exe = S("spirv-opt.exe");
#else
        Str opt_exe = S("spirv-opt");
#endif
        // Prefer spirv-opt bundled next to shaderpack, else on PATH; skip gracefully on end-user PCs without spirv-tools.
        isize slash = str_last_index_any(g_exe, "/\\");
        if (slash >= 0) {
            Str cand = str_concat(str_to(g_exe, slash + 1), opt_exe);
            if (path_exists(cand)) spirv_opt = cand;
        }
        if (spirv_opt.n == 0) {
            Str probe_cmd[2] = {opt_exe, S("--version")};
            Spawn_Result sr = dxil_spawn(Slice<Str>{probe_cmd, 2});
            if (sr.exited && sr.code == 0 && sr.err.n == 0) spirv_opt = opt_exe;
        }
        if (spirv_opt.n == 0) {
            outfln("shaderpack --xenos: spirv-opt not found; skipping offline SPIR-V optimization");
        } else {
            did_opt = true;
            Str opt_dir = S("tmp/work/spv_opt");
            isize oslash = str_last_index_any(opts.out, "/\\");
            if (oslash >= 0) opt_dir = str_concat(str_to(opts.out, oslash + 1), S("spv_opt"));
            if (!path_exists(opt_dir)) make_directory_all(opt_dir);
            i64 t_opt = time_tick();
            Opt_Pool opool = {};
            opool.modules = modules.list.slice();
            opool.dir = opt_dir;
            opool.tool = spirv_opt;
            opool.target_env = target_env;
            opool.last_pct = 59;
            run_threads(jobs, opt_worker, &opool);
            remove_file(opt_dir);
            i64 opt_time = time_tick() - t_opt;
            if (opool.failed > 0) fail("spirv-opt failed on %d of %d modules", opool.failed, modules.list.len);
            double pct = opool.pre_sz > 0 ? 100.0 * (double)(opool.pre_sz - opool.post_sz) / (double)opool.pre_sz : 0.0;
            outfln("shaderpack --xenos: spirv-opt -O: %d modules, %.2f MB -> %.2f MB (%.1f%% smaller) in %s on %d threads",
                   modules.list.len, (double)opool.pre_sz / 1e6, (double)opool.post_sz / 1e6, pct, duration_str(opt_time), jobs);
        }
    }

    // compress (zlib level 9, as version 2), the modules shared out among the threads
    i64 t1 = time_tick();
    isize cbase = did_opt ? 80 : 60;
    Compress_Pool cpool = {};
    cpool.modules = modules.list.slice();
    cpool.base_pct = cbase;
    cpool.span_pct = 98 - cbase;
    cpool.last_pct = cbase - 1;
    run_threads(jobs, compress_worker, &cpool);
    i64 compress_time = time_tick() - t1;

    // the xenos table, by (hash_hi, hash_lo, stage)
    Array<isize> order = xenos_table_order(mc);
    Strings st = {};
    intern(&st, S(""));
    Xenos_Tables t = {};
    Buf overlays = {};
    for (isize i : order) {
        xenos::Meta *m = &pool.results[i].meta;
        xenos_table_row(&t, &st, &mc->shaders[i], m, pool.results[i].module);
        if (abi6) for (u32 mask : m->overlay.literal_row_mask) overlays.put32(mask);
    }
    st.data.align4();
    Buf module_table = {}, blob = {};
    u32 blob_off = 0;
    isize unique_raw = 0;
    for (Module &m : modules.list) {
        module_table.put32(blob_off);
        module_table.put32((u32)m.compressed.len);
        module_table.put32((u32)m.code.len);
        module_table.put32(crc32(m.code.data, (size_t)m.code.len));
        module_table.put32((u32)m.hash);
        module_table.put32((u32)(m.hash >> 32));
        blob.bytes(m.compressed.data, m.compressed.len);
        blob_off += (u32)m.compressed.len;
        unique_raw += m.code.len;
    }
    u32 header_size = abi6 ? XENOS_HEADER_SIZE_ABI6 : XENOS_HEADER_SIZE;
    Buf file = {};
    file.b.resize(header_size);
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
    u32 abi6_header[6] = {};
    if (abi6) {
        u32 module_meta_offset = (u32)file.len();
        Array<u32> image_keys = {}, sampler_keys = {};
        for (Module &m : modules.list) {
            m.meta.first_image_key = (u32)image_keys.len;
            m.meta.first_sampler_key = (u32)sampler_keys.len;
            m.meta.image_count = (u16)m.image_keys.len;
            m.meta.sampler_count = (u16)m.sampler_keys.len;
            put_module_meta(&file, m.meta);
            image_keys.append(m.image_keys);
            sampler_keys.append(m.sampler_keys);
        }
        u32 entry_overlay_offset = (u32)file.len();
        file.str(overlays.view());
        u32 image_key_offset = (u32)file.len();
        for (u32 key : image_keys) file.put32(key);
        u32 sampler_key_offset = (u32)file.len();
        for (u32 key : sampler_keys) file.put32(key);
        u32 h6[6] = {module_meta_offset, entry_overlay_offset, (u32)image_keys.len, image_key_offset, (u32)sampler_keys.len, sampler_key_offset};
        memcpy(abi6_header, h6, sizeof h6);
    }
    u32 string_offset = (u32)file.len();
    file.str(st.data.view());
    file.align4();
    u32 blob_offset = (u32)file.len();
    file.str(blob.view());
    Buf header = {};
    u32 hv[21] = {0x50533348, XENOS_PACK_VERSION, header_size, (u32)file.len(), opts.xenos_abi, (u32)modules.list.len, module_offset,
                  (u32)n, xenos_offset, t.ntex, texture_offset, t.nel, element_offset, t.ndef, def_offset, t.nstream,
                  stream_offset, (u32)st.data.len(), string_offset, (u32)blob.len(), blob_offset};
    for (u32 v : hv) header.put32(v);
    header.put32(crc32(file.b.data + header_size, (size_t)(blob_offset - header_size)));
    header.put32((u32)tess_vs);
    header.put32((u32)tess_tcs);
    header.put32((u32)rect_masks.len);
    header.put32(rect_offset);
    if (abi6) for (u32 v : abi6_header) header.put32(v);
    if (header.len() != (isize)header_size) fail("internal: version 3 header is %d bytes", header.len());
    memcpy(file.b.data, header.b.data, header_size);
    if (!write_entire_file(opts.out, file.view())) fail("cannot write %s", opts.out);
    if (opts.progress) {
        outfln("PROGRESS 100 Shader pack ready");
        out_flush();
    }
    if (opts.xenos_modules.n > 0) {
        make_directory(opts.xenos_modules);
        for (isize mi = 0; mi < modules.list.len; mi++) {
            Str path = tfmt("%s/%d.spv", opts.xenos_modules, mi);
            if (!write_entire_file(path, modules.list[mi].code.data, modules.list[mi].code.len)) fail("cannot write %s", path);
        }
    }

    // readable manifest
    Buf mb = {};
    mb.str("# microcode_fnv64\tstage\tmodel\tmodule\tflags\tparam_gen\tcolor_out\tvs_out\tps_in\ttextures\telements\tdefs\tmemexport_streams\tsource\n");
    for (isize i : order) {
        Microcode_Shader *s = &mc->shaders[i];
        xenos_manifest_row(&mb, s, &pool.results[i].meta, pool.results[i].module);
        sb_fmt(&mb, "\t%s\n", s->sources.len > 0 ? s->sources[0].name : S(""));
    }
    write_file(afmt("%s.tsv", opts.out), mb.view());

    isize stages[2] = {};
    for (Microcode_Shader &s : mc->shaders) stages[tmin((int)s.stage, 1)] += 1;
    outfln("shaderpack --xenos: %d maps: %d unique retail shaders (vs %d, ps %d) translated in %s on %d threads, 0 failed", maps, n,
           stages[0], stages[1], duration_str(translate_time), jobs);
    outfln("shaderpack --xenos: execution models: vertex %d, tessellation evaluation %d, fragment %d, compute %d; + 2 tessellation helpers, %d rectangle-list geometry shaders",
           by_model[0], by_model[2], by_model[4], by_model[5], rect_masks.len);
    outfln("shaderpack --xenos: %s: %d modules, SPIR-V %.1f MB (%.1f MB unique), %.2f MB compressed in %s; pack %.2f MB (ABI version %d)",
           opts.out, modules.list.len, (double)raw_total / 1e6, (double)unique_raw / 1e6, (double)blob.len() / 1e6,
           duration_str(compress_time), (double)file.len() / 1e6, opts.xenos_abi);
}
