// port/tools/datagen: retail data and functions the game refers to but no unit defines (GAME-CHANGES B5, plan
// criterion P3). `survey` sorts data stubs (below); `functions` sorts function stubs (see functions_survey).
// For data, the Xbox build copies the bytes from the retail image; the PC build needs them defined in source. This
// tool reads the retail image and sorts the data by what defining it in source takes.
//
// usage: datagen survey NAMES.txt RETAIL.pe REPO > survey.tsv
//   NAMES.txt  data symbols to survey, one raw linker name per line (`_name` for C, `?name@@3...` for C++)
//   RETAIL.pe  local/reference/default.pe: the loaded image, indexed by RVA (its section headers' raw offsets do not
//              apply)
//   REPO       repository root: addresses from every `// @address 0xRVA name` line in tu/ and from
//              metadata/matching/data-owners.tsv (offset-0 rows)
//
// Columns: name, rva, section, size (to the next known address, at most 64 KiB), nonzero bytes, image-pointer words
// (big-endian words inside the image), pointer targets by kind (function, string, vtable, data, other), class.
// Classes: zero (retail holds zeros: the zero stub is right), text or wtext (a narrow or wide character array), scalar
// (other data with no pointers), strings (pointers to strings only, plus scalars), pointers (other pointers), vtable
// (the first word points at a vtable: an object of a class with virtual functions), unknown (no retail address).

#include "../common/tool.h"

static const u32 IMAGE_BASE = 0x82000000;
static const u32 IMAGE_END = 0x83200000;
// Section bounds of the TU2 (12070) image: .rdata 0x400..0x5e758, .text 0x90000, BINK ..0x73509c, .data 0x740000
// (initialized to 0x7e9a00, zero-filled to 0x11fdc98). TU0 (11855) was 0x5d880 / 0x80000 / 0x720000 / 0x7c8a00 /
// 0x11db518.
static const u32 RDATA_LO = 0x400;
static const u32 RDATA_HI = 0x5e758;
static const u32 TEXT_LO = 0x90000;
static const u32 TEXT_HI = 0x740000; // .text, BINK
static const u32 DATA_LO = 0x740000;
static const u32 DATA_INIT_HI = 0x7e9a00;

static Array<Str> read_lines(Str path) {
    Array<u8> data;
    if (!read_entire_file(path, &data)) {
        errfln("datagen: cannot read %s", path);
        tool_exit(1);
    }
    Array<Str> lines = {};
    for (Str line : str_split_lines(str_of(data.data, data.len))) {
        Str trimmed = str_trim_right(line, "\r ");
        if (trimmed.n > 0) lines.push(trimmed);
    }
    return lines;
}

// the .cpp / .c files one directory below dir (tu/<library>/<unit>), in the order the system lists them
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

// The rva a raw linker name was given: by its own spelling, its C spelling without the COFF underscore, or, for a
// C++ name, the identifier its `// @address` line uses.
static bool lookup(Str raw, const Map<Str, u32> &rva_of, u32 *rva) {
    if (u32 *v = rva_of.find(raw)) { *rva = *v; return true; }
    if (str_has_prefix(raw, "_")) {
        if (u32 *v = rva_of.find(str_from(raw, 1))) { *rva = *v; return true; }
    }
    if (str_has_prefix(raw, "?")) {
        isize at = str_index(raw, "@@");
        if (at > 1) {
            if (u32 *v = rva_of.find(str_sub(raw, 1, at))) { *rva = *v; return true; }
        }
    }
    return false;
}

static u32 next_start(const Array<u32> &starts, u32 rva) {
    isize lo = 0, hi = starts.len;
    while (lo < hi) {
        isize mid = (lo + hi) / 2;
        if (starts[mid] <= rva) lo = mid + 1;
        else hi = mid;
    }
    return lo < starts.len ? starts[lo] : rva + 4096;
}

static const char *section_of(u32 rva) {
    if (rva >= RDATA_LO && rva < RDATA_HI) return ".rdata";
    if (rva >= TEXT_LO && rva < TEXT_HI) return "code";
    if (rva >= DATA_LO && rva < DATA_INIT_HI) return ".data";
    if (rva >= DATA_INIT_HI && rva < 0x11fdc98) return ".bss";
    return "other";
}

// A NUL-terminated run of printable bytes (at least one).
static bool looks_like_string(const Array<u8> &image, isize at) {
    isize n = 0;
    for (isize k = at; k < image.len && n < 512; k++) {
        u8 c = image[k];
        if (c == 0) return n > 0;
        if (c < 0x09 || (c > 0x0d && c < 0x20) || c == 0x7f) return false;
        n++;
    }
    return false;
}

// A character array: printable text up to a NUL, then only NULs (narrow), or the same in big-endian UTF-16 (wide).
static bool is_text(const u8 *bytes, isize len, bool wide) {
    isize step = wide ? 2 : 1;
    isize n = 0, k = 0;
    for (; k + step <= len; k += step) {
        u32 c = wide ? (u32)bytes[k] << 8 | bytes[k + 1] : bytes[k];
        if (c == 0) break;
        if (c < 0x09 || (c > 0x0d && c < 0x20) || c == 0x7f || (!wide && c >= 0x80 && c < 0xa0)) return false;
        n++;
    }
    if (n == 0 || k + step > len) return false;
    for (; k < len; k++) if (bytes[k] != 0) return false;
    return true;
}

static void print_counts(const Map<Str, isize> &counts) {
    Array<Str> keys = {};
    counts.each([&](const Str &k, const isize &) { keys.push(k); });
    tool_sort(keys);
    for (Str k : keys) errf("datagen: %s %d\n", k, counts.get(k));
}

// `?name@scope@outer@@...` -> `outer::scope::name`, the demangled spelling retail-names.tsv uses: retail mangles
// members with the PowerPC convention (QAA) where clang's x86 build mangles thiscall (QAE), so the mangled spellings
// differ while the scoped name does not.
static bool ms_scoped_name(Str name, Str *out) {
    if (!str_has_prefix(name, "?") || str_has_prefix(name, "??")) return false;
    isize end = str_index(name, "@@");
    if (end < 0) return false;
    Array<Str> parts = str_split(str_sub(name, 1, end), "@");
    for (isize i = 0, j = parts.len - 1; i < j; i++, j--) tswap(parts[i], parts[j]);
    *out = str_join(parts.slice(), S("::"));
    return true;
}

// MS mangling: the function-class letter after `@@` marks a virtual member (E/F private, M/N protected, U/V public).
static bool ms_is_virtual(Str name) {
    if (!str_has_prefix(name, "?")) return false;
    isize at = str_index(name, "@@");
    if (at < 0 || at + 2 >= name.n) return false;
    switch (name.p[at + 2]) {
    case 'E': case 'F': case 'M': case 'N': case 'U': case 'V': return true;
    }
    return false;
}

static void each_address_line(Str repo, void (*fn)(void *, Str name, u64 rva), void *user) {
    for (Str unit : list_units(afmt("%s/tu", repo))) {
        Array<u8> data;
        if (!read_entire_file(unit, &data)) continue;
        for (Str line : str_split_lines(str_of(data.data, data.len))) {
            Str rest = str_trim_space(line);
            if (!str_has_prefix(rest, "// @address 0x")) continue;
            Array<Str> fields = str_fields(rest);
            if (fields.len < 4) continue;
            u64 rva;
            if (!parse_u64_base(str_trim_prefix(fields[2], "0x"), 16, &rva)) continue;
            if (rva >= IMAGE_BASE) rva -= IMAGE_BASE;
            fn(user, fields[3], rva);
            fields.free_all();
        }
    }
}

// datagen functions NAMES.txt JUDGE_BUILD RETAIL_NAMES.tsv REPO > function-gaps.tsv
//   NAMES.txt         function stubs, one name per line (stubgen's manifest spelling)
//   JUDGE_BUILD       a judge run's build directory: link.tsv (every function the image compiles from tu/, by
//                     retail address) and placed-alternates.tsv (caller names the Xbox build binds by address)
//   RETAIL_NAMES.tsv  local/debugnames/retail-names.tsv (dev-map names, demangled names and ICF aliases by rva)
//   REPO              metadata/matching/library-functions.tsv and the `// @address` lines in tu/
// Columns: name, rva, class, defined_as (split: the symbol tu/ compiles at that address), object (library code: the
// retail object file). Classes:
//   folded     retail folded the function into another with identical code (ICF), which tu/ compiles: the source
//              must define this one too (the same body);
//   split      tu/ compiles the function under another name: the caller's name or signature differs from the
//              definition's (the fix is in source: one name);
//   generated  compiler-generated retail code (a constructor, an initializer, a vector iterator): the source must
//              give the compiler what it needs to generate it (a real class, a real object);
//   library    prebuilt SDK or middleware code the Xbox build links as is: the port implements it;
//   virtual    no retail address: a virtual method a compiled vtable refers to, which the decomp defines as a free
//              function or not at all (the fix is in source: a real member function);
//   unknown    no retail address and not virtual.
static void functions_survey(Str names_path, Str judge, Str retail_names_path, Str repo) {
    Array<Str> names = read_lines(names_path);
    Map<Str, Str> placed = {};     // rva -> symbol compiled from tu/
    Map<Str, Str> rva_of = {};     // any known spelling -> rva
    Map<Str, Str> folded_rva = {}; // names retail folded into another function (identical code, ICF) -> rva
    {
        Array<Str> lines = read_lines(afmt("%s/link.tsv", judge));
        for (isize i = 0; i < lines.len; i++) {
            Array<Str> cols = str_split(lines[i], "\t");
            if (i > 0 && cols.len >= 2) placed.set(cols[0], cols[1]);
        }
    }
    {
        Array<Str> lines = read_lines(afmt("%s/placed-alternates.tsv", judge));
        for (isize i = 0; i < lines.len; i++) {
            Array<Str> cols = str_split(lines[i], "\t");
            if (i > 0 && cols.len >= 2 && !rva_of.has(cols[1])) rva_of.set(cols[1], cols[0]);
        }
    }
    {
        Array<Str> lines = read_lines(retail_names_path);
        for (isize i = 0; i < lines.len; i++) {
            Array<Str> cols = str_split(lines[i], "\t");
            if (i == 0 || cols.len < 8) continue;
            Str spellings[2] = {cols[6], cols[7]};
            for (Str spelling : spellings)
                if (spelling.n > 0 && !rva_of.has(spelling)) rva_of.set(spelling, cols[0]);
            if (cols.len >= 11) {
                Str joined = str_join(str_split(cols[10], ",").slice(), S(" "));
                for (Str alias : str_fields(joined))
                    if (!folded_rva.has(alias)) folded_rva.set(alias, cols[0]);
            }
        }
    }
    each_address_line(repo, [](void *u, Str name, u64 rva) {
        Map<Str, Str> *rva_of = (Map<Str, Str> *)u;
        if (!rva_of->has(name)) rva_of->set(name, afmt("0x%x", rva));
    }, &rva_of);
    struct Library {
        Str state, object;
    };
    Map<Str, Library> library = {}; // rva -> state, object
    {
        Array<Str> lines = read_lines(afmt("%s/metadata/matching/library-functions.tsv", repo));
        for (isize i = 0; i < lines.len; i++) {
            Array<Str> cols = str_split(lines[i], "\t");
            if (i > 0 && cols.len >= 3) library.set(cols[0], Library{cols[1], cols[2]});
        }
    }

    Buf b = {};
    b.str("name\trva\tclass\tdefined_as\tobject\n");
    Map<Str, isize> counts = {};
    for (Str name : names) {
        Str rva = {};
        bool found = false;
        if (Str *v = rva_of.find(name)) {
            rva = *v;
            found = true;
        }
        Str scoped;
        if (!found && ms_scoped_name(name, &scoped)) {
            if (Str *v = rva_of.find(scoped)) {
                rva = *v;
                found = true;
            }
        }
        bool folded = false;
        if (!found) {
            if (Str *v = folded_rva.find(name)) {
                rva = *v;
                found = true;
            }
            if (!found && ms_scoped_name(name, &scoped)) {
                if (Str *v = folded_rva.find(scoped)) {
                    rva = *v;
                    found = true;
                }
            }
            folded = found;
        }
        Str klass = S("unknown"), defined_as = S("-"), object = S("-");
        if (!found) {
            rva = S("-");
            if (ms_is_virtual(name)) klass = S("virtual");
        } else if (Str *p = placed.find(rva)) {
            klass = folded ? S("folded") : S("split");
            defined_as = *p;
        } else if (Library *l = library.find(rva)) {
            klass = str_eq(l->state, "generated") ? S("generated") : S("library");
            object = l->object;
        }
        counts[klass] += 1;
        sb_fmt(&b, "%s\t%s\t%s\t%s\t%s\n", name, rva, klass, defined_as, object);
    }
    out_write(stdout, b.view());
    print_counts(counts);
}

int tool_main(Slice<Str> args) {
    if (args.len == 6 && str_eq(args[1], "functions")) {
        functions_survey(args[2], args[3], args[4], args[5]);
        return 0;
    }
    if (args.len != 5 || !str_eq(args[1], "survey")) {
        errfln("usage: datagen survey NAMES.txt RETAIL.pe REPO > survey.tsv\n       datagen functions NAMES.txt JUDGE_BUILD RETAIL_NAMES.tsv REPO > function-gaps.tsv");
        tool_exit(2);
    }
    Array<Str> names = read_lines(args[2]);
    Array<u8> image;
    if (!read_entire_file(args[3], &image)) {
        errfln("datagen: cannot read %s", args[3]);
        tool_exit(1);
    }
    Str repo = args[4];

    // Known addresses: name -> rva, and every rva that starts something (for sizes and target kinds).
    struct Known {
        Map<Str, u32> rva_of;
        Map<u32, Str> name_at;
        Array<u32> starts;
        void add(Str name, u32 rva) {
            if (!rva_of.has(name)) rva_of.set(name, rva);
            if (!name_at.has(rva)) name_at.set(rva, name);
            starts.push(rva);
        }
    } known = {};
    {
        Array<Str> lines = read_lines(afmt("%s/metadata/matching/data-owners.tsv", repo));
        for (isize i = 0; i < lines.len; i++) {
            if (i == 0) continue;
            Array<Str> cols = str_split(lines[i], "\t");
            if (cols.len < 7 || !str_eq(cols[5], "0")) continue;
            u64 va;
            bool ok = parse_u64_base(str_trim_prefix(cols[0], "0x"), 16, &va);
            if (ok && va >= IMAGE_BASE) known.add(cols[4], (u32)(va - IMAGE_BASE));
        }
    }
    each_address_line(repo, [](void *u, Str name, u64 rva) { ((Known *)u)->add(name, (u32)rva); }, &known);
    tool_sort(known.starts);

    // A vtable: a data-owners name `??_7...`.
    Map<u32, bool> is_vtable = {};
    known.name_at.each([&](const u32 &rva, const Str &name) {
        if (str_has_prefix(name, "??_7")) is_vtable.set(rva, true);
    });

    Buf b = {};
    b.str("name\trva\tsection\tsize\tnonzero\tpointers\tfunction\tstring\tvtable\tdata\tother\tclass\n");
    Map<Str, isize> counts = {};
    for (Str raw : names) {
        u32 rva;
        if (!lookup(raw, known.rva_of, &rva)) {
            sb_fmt(&b, "%s\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\tunknown\n", raw);
            counts[S("unknown")] += 1;
            continue;
        }
        u32 size = next_start(known.starts, rva) - rva;
        size = tmin(size, (u32)0x10000);
        const char *section = section_of(rva);
        isize nonzero = 0, pointers = 0;
        isize kinds[5] = {}; // function, string, vtable, data, other
        bool first_vtable = false;
        isize end = tmin((isize)(u32)(rva + size), image.len);
        for (isize k = (isize)rva; k < end; k++) if (image[k] != 0) nonzero++;
        for (isize k = (isize)rva; k + 4 <= end; k += 4) {
            u32 word = be32_at(&image[k]);
            if (word < IMAGE_BASE || word >= IMAGE_END) continue;
            pointers++;
            u32 target = word - IMAGE_BASE;
            if (target >= TEXT_LO && target < TEXT_HI) {
                kinds[0]++;
            } else if (is_vtable.get(target)) {
                kinds[2]++;
                if (k == (isize)rva) first_vtable = true;
            } else if (known.name_at.has(target)) {
                kinds[3]++;
            } else if (target >= RDATA_LO && target < RDATA_HI && looks_like_string(image, (isize)target)) {
                kinds[1]++;
            } else {
                kinds[4]++;
            }
        }
        // image[rva:end] (only read when the datum has nonzero bytes, so rva is inside the image)
        const u8 *bytes = image.data + tmin((isize)rva, image.len);
        isize blen = end - (isize)rva;
        if (blen < 0) blen = 0;
        const char *klass;
        if (nonzero == 0) klass = "zero";
        else if (first_vtable) klass = "vtable";
        else if (pointers == 0 && is_text(bytes, blen, false)) klass = "text";
        else if (pointers == 0 && is_text(bytes, blen, true)) klass = "wtext";
        else if (pointers == 0) klass = "scalar";
        else if (kinds[1] == pointers) klass = "strings";
        else klass = "pointers";
        counts[S(klass)] += 1;
        sb_fmt(&b, "%s\t0x%x\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\n", raw, rva, section, size, nonzero, pointers,
               kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], klass);
    }
    out_write(stdout, b.view());
    print_counts(counts);
    return 0;
}
