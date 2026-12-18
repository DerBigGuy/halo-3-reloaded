// port/tools/stubgen: stage-1 stubs. Writes one assembly file (GNU syntax; COFF or ELF) that defines every symbol
// the host link leaves undefined, so the binary links before port/sdk implements the SDK and before the game's
// missing definitions land:
//   function  pushes its own name and calls port_stub_called (port/sdk/runtime), which reports it and stops;
//   data      zeroed storage in .bss, sized from metadata/matching/data-owners.tsv (gap to the next owned address,
//             at most 64 KiB), else 4 KiB or the retail survey's size (RETAIL_DATA.tsv) if larger;
//   import    COFF only: `__imp_X`, the import slot through which code reads what the game declares
//             __declspec(dllimport) (the Xbox kernel's exported data: XboxKrnlVersion, KeDebugMonitorData). ELF drops
//             the attribute and binds the reference to X itself, so on both hosts X is the stub (by the rules here;
//             data when its C name says nothing else) and the COFF slot holds X's address. A zeroed slot would make the
//             first read through it a fault at address 0.
// A symbol is a function when the MS mangling says so, or, for C names, when any relocation to it is a call
// (IMAGE_REL_I386_REL32, R_386_PC32, R_386_PLT32) or when no game object refers to it (a library pulled it in);
// otherwise it is data.
//
// usage: stubgen coff|elf UNDEFINED.txt RELOCS.txt DATA_OWNERS.tsv [DEFINED.txt [ALIASES.ld [MANIFEST.tsv [RETAIL_DATA.tsv]]]] > stubs.s
//   UNDEFINED.txt  one raw symbol name per line (as the linker reports it with demangling off)
//   RELOCS.txt     `llvm-objdump -r` over the objects
//   DEFINED.txt    external symbols the objects define, one per line (`llvm-nm --defined-only --extern-only`). A data
//                  name becomes an alternate name for a definition when its datum has exactly one global C++
//                  definition, or when it names the same retail address (data-owners.tsv, `// @address` lines in tu/)
//                  as exactly one defined datum; otherwise it is a stub.
//   ALIASES.ld     ELF only: the alternate names, as linker-script assignments (`"name" = "definition";`). COFF
//                  puts them in the stubs' .drectve section (/alternatename) instead.
//   MANIFEST.tsv   one row per stub: kind (function, quiet, data, poisoned, constant, alias, tls, import) and the name in its
//                  MS spelling, without COFF's C underscore (the input of port/tools/datagen).
//   RETAIL_DATA.tsv  `datagen survey` of this link's data stubs (the manifest's `data` rows): which have retail
//                  values. Without it nothing is poisoned, so port/build/link-stage1.sh runs stubgen once for the
//                  manifest, surveys it, and runs it again with the survey. A name the survey places at a retail
//                  code address becomes a function stub: the game only takes its address (atexit, callbacks).
// ELF objects name MS-mangled symbols with `!` for `@` (port/build/elf-names.sh): the analysis reads `!` as `@`, the
// assembly keeps the linker's spelling, and a stub reports the MS spelling.
//
// Retail data the game has not defined in source yet must not read as zeros without anyone noticing. A datum whose
// retail bytes are not all zero (RETAIL_DATA.tsv) is "poisoned": it gets pages of its own and a row in
// port_poison_table, and the runtime protects those pages before the static constructors run, so the first access
// stops the run and names the datum, as a function stub does (port/sdk/runtime/stub_report.c). The survey is made
// from the tree being linked: a datum the game renames is surveyed under its new name.
//
// usage: stubgen forward FORWARD.txt > forward.s
//   Windows host only. FORWARD.txt lists Win32 functions as `Name@bytes` (the stdcall decoration), one per line;
//   `#` starts a comment. For each, a cdecl `_Name` (how the game calls the Xbox API, without __stdcall) that
//   pushes its arguments again and calls the host's `__imp__Name@bytes`. Only for calls whose Xbox and Win32 forms
//   mean the same thing.

#include "../common/tool.h"

static const u64 IMAGE_BASE = 0x82000000;

enum Kind { Function, Data };

static Array<Str> read_lines(Str path) {
    Array<u8> data;
    if (!read_entire_file(path, &data)) {
        errfln("stubgen: cannot read %s", path);
        tool_exit(1);
    }
    Array<Str> lines = {};
    for (Str line : str_split_lines(str_of(data.data, data.len))) {
        Str trimmed = str_trim_right(line, "\r ");
        if (trimmed.n > 0) lines.push(trimmed);
    }
    return lines;
}

static void write_file(Str path, Str text) {
    if (!write_entire_file(path, text)) {
        errfln("stubgen: cannot write %s", path);
        tool_exit(1);
    }
}

// The MS spelling of a linker name: ELF objects spell `@` as `!` (port/build/elf-names.sh).
static Str ms_name(Str name, bool coff) {
    if (coff || !str_contains(name, "!")) return name;
    return str_replace_all(name, S("!"), S("@"));
}

// MS mangling: after the name scope's closing "@@" (or "@" before a scope), 0-4 mark a variable, 6/7 a vftable or
// vbtable, a letter a function. C names fall back to their relocations.
static Kind classify(Str name, bool called) {
    if (str_has_prefix(name, "?")) {
        if (str_has_prefix(name, "??_7") || str_has_prefix(name, "??_8")) return Data;
        isize at = str_index(name, "@@");
        if (at >= 0 && at + 2 < name.n) {
            char c = name.p[at + 2];
            if (c >= '0' && c <= '4') return Data;
        }
        return Function;
    }
    Str base = str_trim_prefix(name, "_");
    if (str_has_prefix(base, "DAT_")) return Data;
    if (str_has_prefix(base, "FUN_")) return Function;
    return called ? Function : Data;
}

static bool data_size(Str name, bool coff, const Map<Str, u64> &by_name, const Map<u64, u64> &by_va, u64 *size) {
    if (u64 *s = by_name.find(name)) { *size = *s; return true; }
    Str c_name = coff ? str_trim_prefix(name, "_") : name;
    if (u64 *s = by_name.find(c_name)) { *size = *s; return true; }
    if (str_has_prefix(c_name, "DAT_")) {
        u64 va;
        if (parse_u64_base(str_from(c_name, 4), 16, &va)) {
            if (u64 *s = by_va.find(va)) { *size = *s; return true; }
        }
    }
    *size = 4096;
    return false;
}

static void forward(Str path) {
    Buf b = {};
    sb_fmt(&b, "# Generated by port/tools/stubgen forward from %s. Do not edit.\n", path);
    isize count = 0;
    for (Str line : read_lines(path)) {
        Str entry = str_trim_space(line);
        isize hash = str_index(entry, "#");
        if (hash >= 0) entry = str_trim_space(str_to(entry, hash));
        if (entry.n == 0) continue;
        isize at = str_index(entry, "@");
        isize bytes = 0;
        bool ok = false;
        if (at > 0) ok = parse_int(str_from(entry, at + 1), &bytes);
        if (!ok || bytes % 4 != 0) {
            errfln("stubgen: bad forward entry: %s", entry);
            tool_exit(1);
        }
        Str name = str_to(entry, at);
        sb_fmt(&b, "\t.text\n\t.globl\t\"_%s\"\n\t.p2align\t4\n\"_%s\":\n\tpushl\t%%ebp\n\tmovl\t%%esp, %%ebp\n", name, name);
        for (isize i = bytes / 4 - 1; i >= 0; i--) sb_fmt(&b, "\tpushl\t%d(%%ebp)\n", 8 + 4 * i);
        sb_fmt(&b, "\tcalll\t*\"__imp__%s@%d\"\n\tmovl\t%%ebp, %%esp\n\tpopl\t%%ebp\n\tretl\n", name, bytes);
        count++;
    }
    out_write(stdout, b.view());
    errf("stubgen: %d forwarders\n", count);
}

// The one global C++ definition (`?name@@3<type>`, no scope) of a C name's datum, when there is exactly one.
static bool alias_target(Str name, Str c_prefix, const Map<Str, Array<Str>> &cpp_by_base, Str *target) {
    if (str_has_prefix(name, "?") || !str_has_prefix(name, c_prefix)) return false;
    Array<Str> *list = cpp_by_base.find(str_from(name, c_prefix.n));
    if (list && list->len == 1) {
        *target = (*list)[0];
        return true;
    }
    return false;
}

// The retail address a linker name was given: by its own spelling, its C spelling without the COFF underscore, or,
// for a C++ name, the identifier a `// @address` line uses.
static bool lookup_va(Str name, Str c_prefix, const Map<Str, u64> &va_of, u64 *va) {
    if (u64 *v = va_of.find(name)) { *va = *v; return true; }
    if (c_prefix.n > 0 && str_has_prefix(name, c_prefix)) {
        if (u64 *v = va_of.find(str_from(name, c_prefix.n))) { *va = *v; return true; }
    }
    if (str_has_prefix(name, "?")) {
        isize at = str_index(name, "@@");
        if (at > 1) {
            if (u64 *v = va_of.find(str_sub(name, 1, at))) { *va = *v; return true; }
        }
    }
    return false;
}

static Array<Str> list_units(Str dir) {
    Array<Str> out = {};
    Array<Dir_Entry> libs;
    if (!read_directory(dir, &libs)) return out;
    for (const Dir_Entry &lib : libs) {
        if (!lib.is_dir) continue;
        Array<Dir_Entry> files;
        if (!read_directory(lib.fullpath, &files)) continue;
        for (const Dir_Entry &f : files)
            if (str_has_suffix(f.name, ".cpp") || str_has_suffix(f.name, ".c")) out.push(f.fullpath);
    }
    return out;
}

// A C function name the null graphics backend answers quietly.
static bool is_quiet(Str name, Str c_prefix, const Array<Str> &prefixes) {
    if (str_has_prefix(name, "?") || !str_has_prefix(name, c_prefix)) return false;
    Str base = str_from(name, c_prefix.n);
    for (Str p : prefixes) if (str_has_prefix(base, p)) return true;
    return false;
}

static void add_alias(Buf *aliases, bool coff, Str name, Str target) {
    if (coff) sb_fmt(aliases, " /alternatename:%s=%s", name, target);
    else sb_fmt(aliases, "\"%s\" = \"%s\";\n", name, target);
}

int tool_main(Slice<Str> args) {
    if (args.len == 3 && str_eq(args[1], "forward")) {
        forward(args[2]);
        return 0;
    }
    if (args.len < 5 || args.len > 9 ||
        (!str_eq(args[1], "coff") && !str_eq(args[1], "elf") && !str_eq(args[1], "coff64") && !str_eq(args[1], "elf64"))) {
        errfln("usage: stubgen coff|elf|coff64|elf64 UNDEFINED.txt RELOCS.txt DATA_OWNERS.tsv [DEFINED.txt [ALIASES.ld [MANIFEST.tsv [RETAIL_DATA.tsv]]]] > stubs.s");
        tool_exit(2);
    }
    bool is64 = str_eq(args[1], "coff64") || str_eq(args[1], "elf64");
    bool coff = str_eq(args[1], "coff") || str_eq(args[1], "coff64");
    bool have_defined = args.len >= 6;
    Array<Str> undefined = read_lines(args[2]);
    Map<Str, bool> wanted = {};
    for (Str name : undefined) wanted.set(name, true);

    // COFF import slots (`__imp_X`, see "import" above): X is what the slot points at, a stub of its own unless the
    // objects define it or the link already wants it under that name.
    Map<Str, bool> imported = {};
    if (coff) {
        Map<Str, bool> defined_names = {};
        if (have_defined) for (Str name : read_lines(args[5])) defined_names.set(name, true);
        Array<Str> targets = {};
        for (Str name : undefined) {
            Str target = str_trim_prefix(name, "__imp_");
            if (target.n == name.n) continue;
            imported.set(target, true);
            if (wanted.get(target) || defined_names.get(target)) continue;
            wanted.set(target, true);
            targets.push(target);
        }
        undefined.append(targets);
    }

    // Relocation kinds per wanted symbol: a call anywhere makes it a function.
    // A name no game object refers to was pulled in by a library archive member, which calls it.
    // Thread-local data is reached from code by its offset in the TLS block (COFF SECREL from a non-debug section;
    // ELF TLS relocations), so its stub goes in the TLS section; debug info uses SECREL for every global.
    Map<Str, bool> called = {}, referenced = {}, thread_local_ = {};
    bool debug_section = false;
    for (Str line : read_lines(args[3])) {
        if (str_has_prefix(line, "RELOCATION RECORDS FOR [")) {
            debug_section = str_contains(line, "[.debug");
            continue;
        }
        Array<Str> fields = str_fields(line);
        if (fields.len < 3) {
            fields.free_all();
            continue;
        }
        Str sym = fields[2];
        if (!coff) {
            // ELF RELA relocations print `symbol+0x...` or `symbol-0x...`; strip the addend.
            isize idx = str_last_index_any(sym, "+-");
            if (idx > 0 && str_has_prefix(str_from(sym, idx + 1), "0x")) sym = str_to(sym, idx);
        }
        if (!wanted.get(sym)) {
            fields.free_all();
            continue;
        }
        referenced.set(sym, true);
        Str t = fields[1];
        if (str_eq(t, "IMAGE_REL_I386_REL32") || str_eq(t, "R_386_PC32") || str_eq(t, "R_386_PLT32") ||
            str_eq(t, "IMAGE_REL_AMD64_REL32") || str_eq(t, "R_X86_64_PLT32")) {
            called.set(sym, true);
        } else if (str_eq(t, "IMAGE_REL_I386_SECREL") || str_eq(t, "IMAGE_REL_AMD64_SECREL")) {
            if (!debug_section) thread_local_.set(sym, true);
        } else {
            static const char *const k_tls[] = {
                "R_386_TLS_LE", "R_386_TLS_LE_32", "R_386_TLS_IE", "R_386_TLS_GOTIE", "R_386_TLS_GD", "R_386_TLS_LDM",
                "R_386_TLS_LDO_32", "R_386_TLS_GOTDESC",
                "R_X86_64_TPOFF32", "R_X86_64_GOTTPOFF", "R_X86_64_TLSGD", "R_X86_64_TLSLD", "R_X86_64_DTPOFF32",
            };
            for (const char *k : k_tls) if (str_eq(t, k)) thread_local_.set(sym, true);
        }
        fields.free_all();
    }

    // Data sizes: owned addresses in order; a datum runs to the next owned address. Only a row at offset 0 starts a
    // datum: the other rows of a name are references into it (a member of a global struct, an array element), and
    // ending the datum at one of them made it as small as the gap after its last referenced member.
    struct Owner {
        u64 va;
        Str name;
    };
    Array<Owner> owners = {};
    {
        Array<Str> lines = read_lines(args[4]);
        for (isize i = 0; i < lines.len; i++) {
            if (i == 0) continue;
            Array<Str> cols = str_split(lines[i], "\t");
            if (cols.len < 5) continue;
            if (cols.len >= 6 && !str_eq(cols[5], "0")) continue;
            u64 va;
            if (parse_u64_base(str_trim_prefix(cols[0], "0x"), 16, &va)) owners.push(Owner{va, cols[4]});
        }
    }
    tool_sort(owners, [](const Owner &a, const Owner &b) { return a.va < b.va; });
    Map<Str, u64> size_by_name = {};
    Map<u64, u64> size_by_va = {};
    for (isize i = 0; i < owners.len; i++) {
        const Owner &o = owners[i];
        u64 size = 4096;
        if (i + 1 < owners.len && owners[i + 1].va > o.va) size = tmin(owners[i + 1].va - o.va, (u64)0x10000);
        size_by_name.set(o.name, size);
        size_by_va.set(o.va, size);
    }

    // One datum, two spellings: a unit declares it `extern "C"` (`_name` in COFF) while its owner defines the C++ name
    // (`?name@@3<type>`). The Xbox build binds both spellings to the retail address; here the C name becomes an
    // alternate name for the one definition (GAME-CHANGES B9), instead of a stub of its own.
    Map<Str, Array<Str>> cpp_by_base = {};
    if (have_defined) {
        for (Str name : read_lines(args[5])) {
            Str ms = ms_name(name, coff);
            if (str_has_prefix(ms, "?")) {
                isize at = str_index(ms, "@@3");
                if (at > 1 && !str_contains(str_sub(ms, 1, at), "@")) cpp_by_base[str_sub(ms, 1, at)].push(name);
            }
        }
    }
    Str c_prefix = (coff && !is64) ? S("_") : S("");

    // One datum, many names: units name a retail address their own way (`// @address 0xRVA name`), and the Xbox build
    // binds every name of an address to the datum there. When exactly one object defines a datum at that address, the
    // other names become alternate names for it.
    // A floating-point constant MSVC names by its bits (`__real@3f800000`, `__real@<16 hex digits>` for a double)
    // gives its value away: a datum at its address that nothing defines (ELF objects have no `__real@` symbols) is
    // that value rather than zero.
    Map<Str, u64> va_of = {};
    Map<u64, Str> real_at = {};
    {
        Array<Str> lines = read_lines(args[4]);
        for (isize i = 0; i < lines.len; i++) {
            if (i == 0) continue;
            Array<Str> cols = str_split(lines[i], "\t");
            if (cols.len < 6 || !str_eq(cols[5], "0")) continue;
            u64 va;
            if (!parse_u64_base(str_trim_prefix(cols[0], "0x"), 16, &va)) continue;
            if (!va_of.has(cols[4])) va_of.set(cols[4], va);
            Str bits = str_trim_prefix(cols[4], "__real@");
            if (bits.n != cols[4].n && (bits.n == 8 || bits.n == 16)) real_at.set(va, bits);
        }
    }
    Str repo = str_trim_suffix(args[4], "/metadata/matching/data-owners.tsv");
    for (Str unit : list_units(afmt("%s/tu", repo))) {
        Array<u8> text;
        if (!read_entire_file(unit, &text)) continue;
        for (Str line : str_split_lines(str_of(text.data, text.len))) {
            Str rest = str_trim_space(line);
            if (!str_has_prefix(rest, "// @address 0x")) continue;
            Array<Str> fields = str_fields(rest);
            if (fields.len < 4) continue;
            u64 va;
            if (!parse_u64_base(str_trim_prefix(fields[2], "0x"), 16, &va)) continue;
            if (va < IMAGE_BASE) va += IMAGE_BASE;
            if (!va_of.has(fields[3])) va_of.set(fields[3], va);
        }
    }
    Map<u64, Array<Str>> defined_at = {};
    if (have_defined) {
        for (Str name : read_lines(args[5])) {
            u64 va;
            if (!lookup_va(ms_name(name, coff), c_prefix, va_of, &va) || (va >= IMAGE_BASE + 0x90000 && va < IMAGE_BASE + 0x740000)) continue; // code
            defined_at[va].push(name);
        }
    }

    // The null graphics backend (port/sdk/d3d/null-functions.txt): functions whose C name starts with a listed prefix
    // return 0 quietly.
    Array<Str> quiet_prefixes = {};
    {
        Array<u8> text;
        if (read_entire_file(afmt("%s/port/sdk/d3d/null-functions.txt", repo), &text)) {
            for (Str line : str_split_lines(str_of(text.data, text.len))) {
                Str entry = str_trim_space(line);
                if (entry.n > 0 && !str_has_prefix(entry, "#")) quiet_prefixes.push(entry);
            }
        }
    }
    isize quiet = 0;

    // Retail data with real values (RETAIL_DATA.tsv: any class but zero and unknown) is poisoned.
    Map<Str, bool> retail_valued = {};
    // A name at a retail code address is a function, even when the game only takes its address (an atexit handler,
    // a callback in a table) and never calls it directly.
    Map<Str, bool> retail_code = {};
    // The survey's size of a datum (the gap to the next named retail address): data the owners table does not know
    // get at least that much (the gap can be short of the datum when a neighbour is named, so never less than 4 KiB).
    Map<Str, u64> retail_size = {};
    if (args.len == 9) {
        Array<u8> text;
        if (!read_entire_file(args[8], &text)) {
            errfln("stubgen: cannot read %s", args[8]);
            tool_exit(1);
        }
        Array<Str> lines = str_split_lines(str_of(text.data, text.len));
        for (isize i = 0; i < lines.len; i++) {
            Array<Str> cols = str_split(lines[i], "\t");
            if (i == 0 || cols.len < 12) continue;
            if (str_eq(str_trim_space(cols[2]), "code")) retail_code.set(cols[0], true);
            u64 n;
            if (parse_u64_base(str_trim_space(cols[3]), 10, &n) && n > 0) retail_size.set(cols[0], tmin(n, (u64)0x10000));
            Str k = str_trim_space(cols[11]);
            if (str_eq(k, "text") || str_eq(k, "wtext") || str_eq(k, "scalar") || str_eq(k, "strings") || str_eq(k, "pointers") ||
                str_eq(k, "vtable"))
                retail_valued.set(cols[0], true);
        }
    }

    Buf aliases = {};
    isize alias_count = 0;
    Buf manifest = {};
    manifest.str("kind\tname\n");
    Buf poison_table = {};
    const char *handler = (coff && !is64) ? "_port_stub_called" : "port_stub_called";
    const char *rodata = coff ? ".rdata,\"dr\"" : ".rodata";
    const char *ptr_dir = is64 ? ".quad" : ".long";
    int ptr_align = is64 ? 3 : 2;
    Buf b = {};
    sb_fmt(&b, "# Generated by port/tools/stubgen (%s): %d stubs. Do not edit.\n", args[1], undefined.len);
    isize functions = 0, data = 0, constants = 0, poisoned = 0, imports = 0;
    Map<Str, bool> aliased = {}; // names the link defines through aliases.ld rather than here
    for (isize i = 0; i < undefined.len; i++) {
        Str name = undefined[i];
        Str ms = ms_name(name, coff); // the analysis reads the MS spelling; the assembly keeps the linker's
        Str neutral = str_has_prefix(ms, "?") ? ms : str_trim_prefix(ms, c_prefix); // the manifest's spelling
        if (str_eq(neutral, "port_poison_table") || str_eq(neutral, "port_poison_count")) continue; // defined below
        Str target = str_trim_prefix(name, "__imp_");
        if (coff && target.n != name.n) {
            imports++;
            sb_fmt(&manifest, "import\t%s\n", str_has_prefix(target, "?") ? target : str_trim_prefix(target, c_prefix));
            sb_fmt(&b, "\t.data\n\t.globl\t\"%s\"\n\t.p2align\t%d\n\"%s\":\n\t%s\t\"%s\"\n", name, ptr_align, name, ptr_dir, target);
            continue;
        }
        // An import slot's target has no relocations of its own: it was not pulled in by a library.
        // On Win64 COFF, RIP-relative data references also use IMAGE_REL_AMD64_REL32; a symbol with a known
        // non-code VA in data-owners.tsv or // @address is data, not a function.
        bool is_known_data = false;
        u64 kva;
        if (lookup_va(ms, c_prefix, va_of, &kva) && (kva < IMAGE_BASE + 0x90000 || kva >= IMAGE_BASE + 0x740000)) is_known_data = true;
        Kind kind = classify(ms, (!is_known_data && (called.get(name) || (!referenced.get(name) && !imported.get(name)))) ||
                                     retail_code.get(neutral));
        if (kind == Function) {
            functions++;
            if (is_quiet(ms, c_prefix, quiet_prefixes)) {
                quiet++;
                sb_fmt(&manifest, "quiet\t%s\n", neutral);
                if (is64) sb_fmt(&b, "\t.text\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\txorl\t%%eax, %%eax\n\tretq\n", name, name);
                else sb_fmt(&b, "\t.text\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\txorl\t%%eax, %%eax\n\txorl\t%%edx, %%edx\n\tretl\n", name, name);
                continue;
            }
            sb_fmt(&manifest, "function\t%s\n", neutral);
            bool mangled = str_has_prefix(ms, "?");
            bool free_function = !mangled || str_contains(ms, "@@YA");
            bool no_arg_member = mangled && !free_function && str_has_suffix(ms, "XZ");
            bool can_return = is64 || free_function || no_arg_member;
            if (is64) {
                if (coff) {
                    sb_fmt(&b, "\t.text\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\tpushq\t%%rcx\n\tsubq\t$32, %%rsp\n\tleaq\t.Lstub_name_%d(%%rip), %%rcx\n\tmovl\t$%d, %%edx\n\tcallq\t%s\n\taddq\t$32, %%rsp\n\tpopq\t%%rcx\n", name, name, i, can_return ? 1 : 0, handler);
                } else {
                    // Called from Win64 ms_abi game code; port_stub_called is SysV AMD64 on Linux.
                    sb_fmt(&b, "\t.text\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\tpushq\t%%rcx\n\tleaq\t.Lstub_name_%d(%%rip), %%rdi\n\tmovl\t$%d, %%esi\n\tcallq\t%s\n\tpopq\t%%rcx\n", name, name, i, can_return ? 1 : 0, handler);
                }
                b.str(no_arg_member ? "\tmovq\t%rcx, %rax\n\tretq\n" : "\txorl\t%eax, %eax\n\tretq\n");
            } else {
                sb_fmt(&b, "\t.text\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\tpushl\t%%ecx\n\tpushl\t$%d\n\tpushl\t$.Lstub_name_%d\n\tcalll\t%s\n\taddl\t$8, %%esp\n\tpopl\t%%ecx\n", name, name, can_return ? 1 : 0, i, handler);
                b.str(no_arg_member ? "\tmovl\t%ecx, %eax\n\tretl\n" : "\txorl\t%eax, %eax\n\txorl\t%edx, %edx\n\tretl\n");
            }
            sb_fmt(&b, "\t.section\t%s\n.Lstub_name_%d:\n\t.asciz\t\"%s\"\n", rodata, i, ms);
            continue;
        }
        Str atarget;
        if (alias_target(ms, c_prefix, cpp_by_base, &atarget)) {
            add_alias(&aliases, coff, name, atarget);
            aliased.set(name, true);
            alias_count++;
            sb_fmt(&manifest, "alias\t%s\n", neutral);
            continue;
        }
        u64 va;
        if (lookup_va(ms, c_prefix, va_of, &va) && !thread_local_.get(name)) {
            Array<Str> *list = defined_at.find(va);
            if (list && list->len == 1) {
                add_alias(&aliases, coff, name, (*list)[0]);
                aliased.set(name, true);
                alias_count++;
                sb_fmt(&manifest, "alias\t%s\n", neutral);
                continue;
            }
            if (Str *bits = real_at.find(va)) {
                sb_fmt(&b, "\t.data\n\t.globl\t\"%s\"\n\t.p2align\t3\n\"%s\":\n\t%s\t0x%s\n", name, name, bits->n == 8 ? ".long" : ".quad", *bits);
                constants++;
                sb_fmt(&manifest, "constant\t%s\n", neutral);
                continue;
            }
        }
        u64 size;
        bool known = data_size(ms, coff, size_by_name, size_by_va, &size);
        if (u64 *n = retail_size.find(neutral)) {
            if (!known) size = tmax(size, *n);
        }
        if (thread_local_.get(name)) {
            // TLS globals are mostly pointers; every thread copies the block.
            data++;
            sb_fmt(&manifest, "tls\t%s\n", neutral);
            sb_fmt(&b, "%s\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\t.zero\t%d\n",
                   coff ? "\t.section\t.tls$PORT,\"dw\"\n" : "\t.section\t.tbss,\"awT\",@nobits\n", name, name, tmin(size, (u64)64));
            continue;
        }
        if (retail_valued.get(neutral)) {
            // Pages of its own, protected at startup: the first access names it.
            poisoned++;
            u64 pages = (size + 4095) / 4096 * 4096;
            sb_fmt(&manifest, "poisoned\t%s\n", neutral);
            sb_fmt(&b, "%s\t.globl\t\"%s\"\n\t.p2align\t12\n\"%s\":\n\t.zero\t%d\n",
                   coff ? "\t.section\t.bss$port_poison,\"bw\"\n" : "\t.section\t.bss.port_poison,\"aw\",@nobits\n", name, name, pages);
            sb_fmt(&b, "\t.section\t%s\n.Lpoison_name_%d:\n\t.asciz\t\"%s\"\n", rodata, i, ms);
            sb_fmt(&poison_table, "\t%s\t\"%s\", %d, .Lpoison_name_%d\n", ptr_dir, name, pages, i);
            continue;
        }
        data++;
        sb_fmt(&manifest, "data\t%s\n", neutral);
        sb_fmt(&b, "\t.bss\n\t.globl\t\"%s\"\n\t.p2align\t4\n\"%s\":\n\t.zero\t%d\n", name, name, size);
    }
    // ELF: the stubs are the game's placeholders and must never interpose on a shared library (the executable would
    // otherwise export, say, its stub `socket` to libvulkan's ICDs, which glibc's dynamic linker would bind to it).
    if (!coff) {
        for (Str name : undefined) {
            if (aliased.get(name)) continue;
            sb_fmt(&b, "\t.hidden\t\"%s\"\n", name);
        }
    }
    // port_poison_table: { address, size, name } per poisoned datum; port_poison_count rows.
    const char *table = (coff && !is64) ? "_port_poison_table" : "port_poison_table";
    const char *count = (coff && !is64) ? "_port_poison_count" : "port_poison_count";
    sb_fmt(&b, "\t.section\t%s\n\t.globl\t%s\n\t.p2align\t%d\n%s:\n%s\t%s\t0, 0, 0\n", rodata, table, ptr_align, table,
           poison_table.view(), ptr_dir);
    sb_fmt(&b, "\t.globl\t%s\n\t.p2align\t%d\n%s:\n\t%s\t%d\n", count, ptr_align, count, ptr_dir, poisoned);
    if (coff) {
        if (alias_count > 0) sb_fmt(&b, "\t.section\t.drectve,\"yn\"\n\t.ascii\t\"%s \"\n", aliases.view());
    } else {
        b.str("\t.section\t.note.GNU-stack,\"\",@progbits\n");
        if (args.len >= 7) {
            Buf script = {};
            script.str("/* Generated by port/tools/stubgen: alternate names. Do not edit. */\n");
            script.str(aliases.view());
            write_file(args[6], script.view());
        }
    }
    if (args.len >= 8) write_file(args[7], manifest.view());
    out_write(stdout, b.view());
    errf("stubgen: %d functions (%d quiet), %d data (%d poisoned), %d constants, %d alternate names\n", functions, quiet,
         data + poisoned, poisoned, constants, alias_count);
    if (coff) errf("stubgen: %d import slots\n", imports);
    return 0;
}
