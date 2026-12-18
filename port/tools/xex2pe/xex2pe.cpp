// port/tools/xex2pe: decrypts and expands a retail or devkit Xbox 360 XEX2 executable (basic compression) into its
// mapped PE image (indexed by RVA from the image base).
//
// Usage: xex2pe <default.xex> <default.pe>

#include "../common/tool.h"

static const u8 k_retail_key[16] = {
    0x20, 0xB1, 0x85, 0xA5, 0x9D, 0x28, 0xFD, 0xC3, 0x40, 0x58, 0x3F, 0xBB, 0x08, 0x96, 0xBF, 0x91,
};
static const u8 k_devkit_key[16] = {};

// ---- AES-128 decryption (FIPS-197 inverse cipher) ----

struct Aes128 {
    u8 round_keys[176];
};

static u8 aes_sbox[256], aes_inv_sbox[256];

static u8 gf_mul(u8 a, u8 b) {
    u8 p = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1) p ^= a;
        u8 hi = a & 0x80;
        a = (u8)(a << 1);
        if (hi) a ^= 0x1b;
        b >>= 1;
    }
    return p;
}

static void aes_tables() {
    // the S-box: the multiplicative inverse in GF(2^8), then the affine transform
    for (int x = 0; x < 256; x++) {
        u8 inv = 0;
        if (x) {
            for (int y = 1; y < 256; y++) {
                if (gf_mul((u8)x, (u8)y) == 1) {
                    inv = (u8)y;
                    break;
                }
            }
        }
        u8 s = inv;
        for (int k = 1; k <= 4; k++) s ^= (u8)((inv << k) | (inv >> (8 - k)));
        s ^= 0x63;
        aes_sbox[x] = s;
        aes_inv_sbox[s] = (u8)x;
    }
}

static void aes_init(Aes128 *a, const u8 key[16]) {
    memcpy(a->round_keys, key, 16);
    u8 rcon = 1;
    for (int i = 16; i < 176; i += 4) {
        u8 t[4] = {a->round_keys[i - 4], a->round_keys[i - 3], a->round_keys[i - 2], a->round_keys[i - 1]};
        if (i % 16 == 0) {
            u8 first = t[0];
            t[0] = (u8)(aes_sbox[t[1]] ^ rcon);
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[first];
            rcon = gf_mul(rcon, 2);
        }
        for (int k = 0; k < 4; k++) a->round_keys[i + k] = (u8)(a->round_keys[i - 16 + k] ^ t[k]);
    }
}

static void aes_decrypt_block(const Aes128 *a, const u8 in[16], u8 out[16]) {
    u8 s[16];
    for (int i = 0; i < 16; i++) s[i] = (u8)(in[i] ^ a->round_keys[160 + i]);
    for (int round = 9; round >= 0; round--) {
        // InvShiftRows (column-major state: byte r + 4c is row r, column c)
        u8 t[16];
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++) t[r + 4 * ((c + r) % 4)] = s[r + 4 * c];
        // InvSubBytes, AddRoundKey
        for (int i = 0; i < 16; i++) s[i] = (u8)(aes_inv_sbox[t[i]] ^ a->round_keys[16 * round + i]);
        if (round == 0) break;
        // InvMixColumns
        for (int c = 0; c < 4; c++) {
            u8 *col = s + 4 * c;
            u8 a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
            col[0] = (u8)(gf_mul(a0, 14) ^ gf_mul(a1, 11) ^ gf_mul(a2, 13) ^ gf_mul(a3, 9));
            col[1] = (u8)(gf_mul(a0, 9) ^ gf_mul(a1, 14) ^ gf_mul(a2, 11) ^ gf_mul(a3, 13));
            col[2] = (u8)(gf_mul(a0, 13) ^ gf_mul(a1, 9) ^ gf_mul(a2, 14) ^ gf_mul(a3, 11));
            col[3] = (u8)(gf_mul(a0, 11) ^ gf_mul(a1, 13) ^ gf_mul(a2, 9) ^ gf_mul(a3, 14));
        }
    }
    memcpy(out, s, 16);
}

static void aes_ecb_decrypt(const u8 key[16], const u8 block[16], u8 out[16]) {
    Aes128 a;
    aes_init(&a, key);
    aes_decrypt_block(&a, block, out);
}

// AES-128-CBC with a zero IV over the whole 16-byte blocks of data
static Array<u8> aes_cbc_decrypt(const u8 key[16], const u8 *data, isize len) {
    Aes128 a;
    aes_init(&a, key);
    isize n = (len / 16) * 16;
    Array<u8> out = {};
    out.resize(n);
    u8 prev[16] = {}, block[16];
    for (isize off = 0; off < n; off += 16) {
        aes_decrypt_block(&a, data + off, block);
        for (int i = 0; i < 16; i++) out[off + i] = (u8)(block[i] ^ prev[i]);
        memcpy(prev, data + off, 16);
    }
    return out;
}

// ---- XEX2 ----

static u32 be32(const Array<u8> &b, isize o) {
    TOOL_CHECK(o >= 0 && o + 4 <= b.len, "read past the end of the XEX2");
    return be32_at(b.data + o);
}
static u16 be16(const Array<u8> &b, isize o) {
    TOOL_CHECK(o >= 0 && o + 2 <= b.len, "read past the end of the XEX2");
    return be16_at(b.data + o);
}

static bool xex_to_image(const Array<u8> &xex, Array<u8> *image_out, Str *err) {
    if (xex.len < 0x18 || memcmp(xex.data, "XEX2", 4) != 0) {
        *err = S("not an XEX2 file");
        return false;
    }
    isize pe_offset = (isize)be32(xex, 8);
    isize security = (isize)be32(xex, 0x10);
    isize count = (isize)be32(xex, 0x14);
    if (pe_offset <= 0 || pe_offset >= xex.len || security + 0x160 > xex.len) {
        *err = S("truncated XEX2 header");
        return false;
    }

    isize format_off = -1;
    for (isize i = 0; i < count; i++) {
        u32 k = be32(xex, 0x18 + 8 * i);
        u32 v = be32(xex, 0x1c + 8 * i);
        if (k == 0x3ff) {
            format_off = (isize)v;
            break;
        }
    }
    if (format_off < 0 || format_off + 8 > xex.len) {
        *err = S("missing XEX2 file format header");
        return false;
    }

    isize fmt_size = (isize)be32(xex, format_off);
    u16 encryption = be16(xex, format_off + 4);
    u16 compression = be16(xex, format_off + 6);
    if (compression != 1) {
        *err = tfmt("compression type %d not supported (expected basic compression = 1)", compression);
        return false;
    }
    if (format_off + fmt_size > xex.len) {
        *err = S("truncated XEX2 compression table");
        return false;
    }

    const u8 *raw = xex.data + pe_offset;
    isize raw_len = ((xex.len - pe_offset) / 16) * 16;
    const u8 *file_key = xex.data + security + 0x150;

    const u8 *keys[2];
    int nkeys = 0;
    if (encryption == 1) {
        keys[nkeys++] = k_retail_key;
        keys[nkeys++] = k_devkit_key;
    } else {
        keys[nkeys++] = nullptr;
    }

    for (int ki = 0; ki < nkeys; ki++) {
        const u8 *payload;
        isize payload_len;
        Array<u8> owned = {};
        if (keys[ki]) {
            u8 session_key[16];
            aes_ecb_decrypt(keys[ki], file_key, session_key);
            owned = aes_cbc_decrypt(session_key, raw, raw_len);
            payload = owned.data;
            payload_len = owned.len;
        } else {
            payload = raw;
            payload_len = raw_len;
        }

        isize blocks = (fmt_size - 8) / 8;
        isize total_size = 0;
        for (isize i = 0; i < blocks; i++) {
            isize data_sz = (isize)be32(xex, format_off + 8 + 8 * i);
            isize zero_sz = (isize)be32(xex, format_off + 12 + 8 * i);
            total_size += data_sz + zero_sz;
        }

        Array<u8> image = {};
        image.resize(total_size);
        isize src_cur = 0, dst_cur = 0;
        bool valid = true;
        for (isize i = 0; i < blocks; i++) {
            isize data_sz = (isize)be32(xex, format_off + 8 + 8 * i);
            isize zero_sz = (isize)be32(xex, format_off + 12 + 8 * i);
            if (src_cur + data_sz > payload_len) {
                valid = false;
                break;
            }
            TOOL_CHECK(dst_cur + data_sz <= image.len, "XEX2 block past the image");
            memcpy(image.data + dst_cur, payload + src_cur, (size_t)data_sz);
            src_cur += data_sz;
            dst_cur += data_sz + zero_sz;
        }
        owned.free_all();
        if (valid && image.len >= 2 && image[0] == 'M' && image[1] == 'Z') {
            *image_out = image;
            return true;
        }
        image.free_all();
    }

    *err = S("decryption did not produce a valid MZ/PE image");
    return false;
}

int tool_main(Slice<Str> args) {
    if (args.len != 3) {
        errfln("usage: xex2pe <in.xex> <out.pe>");
        tool_exit(2);
    }
    aes_tables();
    Array<u8> xex;
    if (!read_entire_file(args[1], &xex)) {
        errfln("xex2pe: cannot read %s", args[1]);
        tool_exit(1);
    }
    Array<u8> image;
    Str err;
    if (!xex_to_image(xex, &image, &err)) {
        errfln("xex2pe: %s: %s", args[1], err);
        tool_exit(1);
    }
    if (!write_entire_file(args[2], image.data, image.len)) {
        errfln("xex2pe: cannot write %s", args[2]);
        tool_exit(1);
    }
    outfln("xex2pe: extracted %s (%d bytes)", args[2], image.len);
    return 0;
}
