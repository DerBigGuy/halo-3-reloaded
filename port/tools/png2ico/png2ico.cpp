// png2ico: packs one or more PNG files (e.g. 16, 32, 48, 64, 128, 256 px) into a deterministic Windows .ico file
// (PNG-in-ICO format, supported on Windows Vista+/10/11, llvm-rc, and NSIS 3+).
//
// Usage: png2ico <out.ico> <in1.png> [in2.png ...]

#include "../common/tool.h"

template <typename... A> TOOL_NORETURN static void fail(const char *f, const A &...a) {
    errf("png2ico: ");
    errfln(f, a...);
    tool_exit(1);
}

struct Entry {
    u32 w, h;
    Array<u8> data;
};

int tool_main(Slice<Str> args) {
    if (args.len < 3) fail("usage: png2ico <out.ico> <in1.png> [in2.png ...]");
    Str out_path = args[1];
    Slice<Str> in_paths = {args.data + 2, args.len - 2};
    if (in_paths.len > 64) fail("too many input images (%d)", in_paths.len);

    static const u8 k_png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    Array<Entry> entries = {};
    isize total_data = 0;
    for (Str p : in_paths) {
        Array<u8> data;
        if (!read_entire_file(p, &data)) fail("cannot read %s", p);
        if (data.len < 24) fail("%s: file too small to be a PNG", p);
        if (memcmp(data.data, k_png_sig, 8) != 0) fail("%s: not a valid PNG signature", p);
        if (data[12] != 'I' || data[13] != 'H' || data[14] != 'D' || data[15] != 'R') fail("%s: missing IHDR chunk", p);
        u32 w = be32_at(&data[16]), h = be32_at(&data[20]);
        if (w == 0 || h == 0 || w > 256 || h > 256) fail("%s: invalid icon dimensions %dx%d (must be 1..256)", p, w, h);
        entries.push(Entry{w, h, data});
        total_data += data.len;
    }

    // ICONDIR, the ICONDIRENTRY array, then the raw PNG payloads
    Buf out = {};
    out.put16(0);
    out.put16(1); // type = ICO
    out.put16((u16)entries.len);
    u32 offset = (u32)(6 + 16 * entries.len);
    for (const Entry &e : entries) {
        out.byte(e.w == 256 ? 0 : (u8)e.w);
        out.byte(e.h == 256 ? 0 : (u8)e.h);
        out.byte(0); // color count (0 for >= 8bpp)
        out.byte(0); // reserved
        out.put16(1);  // color planes
        out.put16(32); // bits per pixel
        out.put32((u32)e.data.len);
        out.put32(offset);
        offset += (u32)e.data.len;
    }
    for (const Entry &e : entries) out.bytes(e.data.data, e.data.len);
    TOOL_CHECK(out.len() == 6 + 16 * entries.len + total_data, "icon size");
    if (!write_entire_file(out_path, out.b.data, out.len())) fail("cannot write %s", out_path);
    return 0;
}
