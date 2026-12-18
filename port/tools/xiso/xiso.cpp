// port/tools/xiso: Xbox 360 ISO (XDVDFS) extractor.
// Supports raw XISO (offset 0), XGD2 / Redump retail Halo 3 ISOs (offset 0x0FD90000), XGD3 (offset 0x02080000), and
// OG Xbox (offset 0x18300000).
//
// Usage:
//   xiso extract [--progress] <halo3.iso> <out_dir>
//   xiso list                 <halo3.iso>

#include "../common/tool.h"

static const i64 k_sector_size = 2048;
static const char k_magic[] = "MICROSOFT*XBOX*MEDIA";
static const u8 k_attr_dir = 0x10;
static const isize k_copy_buf_size = 4 * 1024 * 1024;

static const i64 k_known_offsets[] = {
    0x00000000, // Raw XISO
    0x0FD90000, // XGD2 (Halo 3 retail / Redump)
    0x02080000, // XGD3
    0x18300000, // OG Xbox Redump
};

static u16 le16(const u8 *b, isize len, isize o) {
    TOOL_CHECK(o >= 0 && o + 2 <= len, "directory table read out of range");
    return le16_at(b + o);
}
static u32 le32(const u8 *b, isize len, isize o) {
    TOOL_CHECK(o >= 0 && o + 4 <= len, "directory table read out of range");
    return le32_at(b + o);
}

static bool read_exact_at(FILE *f, i64 offset, u8 *buf, isize n) {
#if defined(_WIN32)
    if (_fseeki64(f, offset, SEEK_SET) != 0) return false;
#else
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return false;
#endif
    return n == 0 || fread(buf, 1, (size_t)n, f) == (size_t)n;
}

static bool find_partition(FILE *f, i64 *part_off, u32 *root_sector, u32 *root_size) {
    u8 hdr[k_sector_size];
    const isize ml = (isize)sizeof k_magic - 1;
    for (i64 off : k_known_offsets) {
        if (!read_exact_at(f, off + 32 * k_sector_size, hdr, k_sector_size)) continue;
        if (memcmp(hdr, k_magic, (size_t)ml) == 0 && memcmp(hdr + 0x7EC, k_magic, (size_t)ml) == 0) {
            *part_off = off;
            *root_sector = le32_at(hdr + 0x14);
            *root_size = le32_at(hdr + 0x18);
            return true;
        }
    }
    return false;
}

struct Context {
    FILE *fd;
    i64 part_off;
    Str out_dir;
    bool list_only, count_only, progress;
    u8 *copy_buf;
    isize files_done;
    i64 bytes_done, total_bytes;
    int last_pct;
    i64 last_emit_mb;
};

static void emit_progress(Context *ctx, Str rel_path, bool force = false) {
    if (!ctx->progress || ctx->total_bytes <= 0) return;
    int pct = (int)((ctx->bytes_done * 100) / ctx->total_bytes);
    if (pct > 99 && !force) pct = 99;
    i64 done_mb = ctx->bytes_done / (1024 * 1024);
    i64 total_mb = ctx->total_bytes / (1024 * 1024);
    if (force || pct > ctx->last_pct || done_mb >= ctx->last_emit_mb + 24) {
        ctx->last_pct = pct;
        ctx->last_emit_mb = done_mb;
        outfln("PROGRESS %d Extracting %s (%d / %d MB)", pct, rel_path, done_mb, total_mb);
        out_flush();
    }
}

static void extract_file(Context *ctx, Str rel_path, u32 sector, u32 size) {
    if (ctx->count_only) {
        ctx->total_bytes += (i64)size;
        return;
    }
    if (ctx->list_only) {
        outfln("%10d  %s", size, rel_path);
        ctx->files_done += 1;
        ctx->bytes_done += (i64)size;
        return;
    }

    Str dst_path = tfmt("%s/%s", ctx->out_dir, rel_path);
    make_directory_all(path_dir(dst_path));

    FILE *out_f = file_open(dst_path, "wb");
    if (!out_f) {
        errfln("xiso: cannot create %s", dst_path);
        tool_exit(1);
    }

    i64 src_off = ctx->part_off + (i64)sector * k_sector_size;
    i64 rem = (i64)size;
    while (rem > 0) {
        isize chunk = (isize)tmin(rem, (i64)k_copy_buf_size);
        if (!read_exact_at(ctx->fd, src_off, ctx->copy_buf, chunk)) {
            errfln("xiso: truncated read for %s at offset 0x%x", rel_path, src_off);
            tool_exit(1);
        }
        if (fwrite(ctx->copy_buf, 1, (size_t)chunk, out_f) != (size_t)chunk) {
            errfln("xiso: write error for %s", dst_path);
            tool_exit(1);
        }
        src_off += chunk;
        rem -= chunk;
        ctx->bytes_done += chunk;
        emit_progress(ctx, rel_path);
    }
    if (fclose(out_f) != 0) {
        errfln("xiso: write error for %s", dst_path);
        tool_exit(1);
    }

    ctx->files_done += 1;
    if (!ctx->progress && size >= 10 * 1024 * 1024) {
        outfln("  extracted %s (%.1f MiB)", rel_path, (double)size / (1024.0 * 1024.0));
    }
}

static void walk_dir_sector(Context *ctx, Str prefix, u32 sector, u32 size);

static void walk_dir_table(Context *ctx, Str prefix, const u8 *table, isize len, isize offset) {
    if (offset < 0 || offset + 14 > len) return;
    if (table[offset] == 0xFF && table[offset + 1] == 0xFF) return;

    isize left = (isize)le16(table, len, offset + 0) * 4;
    isize right = (isize)le16(table, len, offset + 2) * 4;
    u32 sector = le32(table, len, offset + 4);
    u32 size = le32(table, len, offset + 8);
    u8 attr = table[offset + 12];
    isize name_len = (isize)table[offset + 13];

    if (left > 0 && left < len && left != offset) walk_dir_table(ctx, prefix, table, len, left);

    if (name_len > 0 && offset + 14 + name_len <= len) {
        Str name = str_of(table + offset + 14, name_len);
        if (!str_eq(name, ".") && !str_eq(name, "..") && !str_contains_any(name, "/\\")) {
            Str rel = prefix.n == 0 ? str_clone(name) : afmt("%s/%s", prefix, name);
            if ((attr & k_attr_dir) != 0) {
                if (size > 0) {
                    walk_dir_sector(ctx, rel, sector, size);
                } else if (!ctx->list_only && !ctx->count_only) {
                    make_directory_all(tfmt("%s/%s", ctx->out_dir, rel));
                }
            } else {
                extract_file(ctx, rel, sector, size);
            }
            free((void *)rel.p);
        }
    }

    if (right > 0 && right < len && right != offset) walk_dir_table(ctx, prefix, table, len, right);
}

static void walk_dir_sector(Context *ctx, Str prefix, u32 sector, u32 size) {
    if (size == 0 || size > 64 * 1024 * 1024) return;
    u8 *table = (u8 *)mem_alloc(size);
    if (!read_exact_at(ctx->fd, ctx->part_off + (i64)sector * k_sector_size, table, (isize)size)) {
        errfln("xiso: failed reading directory %s (sector %d, size %d)", prefix, sector, size);
        tool_exit(1);
    }
    walk_dir_table(ctx, prefix, table, (isize)size, 0);
    free(table);
}

int tool_main(Slice<Str> args) {
    if (args.len < 3) {
        errfln("usage: xiso extract [--progress] <halo3.iso> <out_dir>");
        errfln("       xiso list                 <halo3.iso>");
        tool_exit(2);
    }
    Str cmd = args[1];
    bool progress = false;
    Array<Str> pos = {};
    for (isize i = 2; i < args.len; i++) {
        if (str_eq(args[i], "--progress")) progress = true;
        else pos.push(args[i]);
    }

    bool list_only = false;
    Str iso_path = {}, out_dir = {"", 0};
    if (str_eq(cmd, "list")) {
        if (pos.len != 1) {
            errfln("usage: xiso list <halo3.iso>");
            tool_exit(2);
        }
        list_only = true;
        iso_path = pos[0];
    } else if (str_eq(cmd, "extract")) {
        if (pos.len != 2) {
            errfln("usage: xiso extract [--progress] <halo3.iso> <out_dir>");
            tool_exit(2);
        }
        iso_path = pos[0];
        out_dir = pos[1];
    } else {
        errfln("xiso: unknown command '%s' (expected 'extract' or 'list')", cmd);
        tool_exit(2);
    }

    FILE *fd = file_open(iso_path, "rb");
    if (!fd) {
        errfln("xiso: cannot open %s", iso_path);
        tool_exit(1);
    }

    i64 part_off;
    u32 root_sector, root_size;
    if (!find_partition(fd, &part_off, &root_sector, &root_size)) {
        errfln("xiso: %s is not a valid Xbox 360 ISO (MICROSOFT*XBOX*MEDIA header not found)", iso_path);
        tool_exit(1);
    }
    if (!list_only) {
        outfln("xiso: found Xbox 360 game partition at offset 0x%x, extracting to %s...", part_off, out_dir);
        make_directory_all(out_dir);
    }

    Context ctx = {};
    ctx.fd = fd;
    ctx.part_off = part_off;
    ctx.out_dir = out_dir;
    ctx.list_only = list_only;
    ctx.progress = progress;
    ctx.copy_buf = (u8 *)mem_alloc(k_copy_buf_size);
    ctx.last_pct = -1;

    if (progress && !list_only) {
        ctx.count_only = true;
        walk_dir_sector(&ctx, Str{"", 0}, root_sector, root_size);
        ctx.count_only = false;
        outfln("PROGRESS 0 Extracting Halo 3 disc (0 / %d MB)", ctx.total_bytes / (1024 * 1024));
        out_flush();
    }

    walk_dir_sector(&ctx, Str{"", 0}, root_sector, root_size);
    if (!list_only) {
        if (progress) {
            outfln("PROGRESS 100 Extracted %d files (%.1f MiB)", ctx.files_done, (double)ctx.bytes_done / (1024.0 * 1024.0));
            out_flush();
        }
        outfln("xiso: extracted %d files (%.1f MiB)", ctx.files_done, (double)ctx.bytes_done / (1024.0 * 1024.0));
    }
    fclose(fd);
    return 0;
}
