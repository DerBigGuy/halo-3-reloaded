// port/sdk/runtime (both hosts): path resolution, header/dimension validation and logging for custom PNG/JPEG map
// images under Modded Maps mode.
//
// Retail Halo 3 opens map preview images only as signed BLF files (<base>{,_sm,_variant,_film,_clip}.blf). When
// Modded Maps is enabled, these helpers let network_storage_cache_load_bitmap_file resolve .png, .jpg and .jpeg files
// ahead of .blf (excluding retail terminal images term_1..term_8) and validate image dimensions before decoding.
#include "port_runtime.h"

#define PORT_CMI_MAX_WIDTH 1920u
#define PORT_CMI_MAX_HEIGHT 1080u

static unsigned int cmi_strlen(const char *s)
{
    unsigned int n = 0;
    if (s == 0)
        return 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static char cmi_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int cmi_is_separator(char c)
{
    return c == '\\' || c == '/' || c == ':';
}

static int cmi_ends_with_ci(const char *str, unsigned int len, const char *suffix)
{
    unsigned int suffix_len = cmi_strlen(suffix);
    if (len < suffix_len)
        return 0;
    const char *tail = str + (len - suffix_len);
    for (unsigned int i = 0; i < suffix_len; i++) {
        if (cmi_lower(tail[i]) != cmi_lower(suffix[i]))
            return 0;
    }
    return 1;
}

static int cmi_copy_stem_ext(const char *stem, unsigned int stem_len, const char *ext,
                             char *out_path, unsigned int out_capacity)
{
    unsigned int ext_len = cmi_strlen(ext);
    if (out_path == 0 || stem_len + ext_len + 1u > out_capacity)
        return 0;
    for (unsigned int i = 0; i < stem_len; i++)
        out_path[i] = stem[i];
    for (unsigned int i = 0; i <= ext_len; i++)
        out_path[stem_len + i] = ext[i];
    return 1;
}

static const char *const k_cmi_raw_exts[3] = { ".png", ".jpg", ".jpeg" };
static const char *const k_cmi_variant_suffixes[4] = { "_sm", "_variant", "_film", "_clip" };

// Returns 1 if the filename portion of `stem` is a retail terminal image (term_1 through term_8, case-insensitive).
static int cmi_is_terminal_stem(const char *stem, unsigned int stem_len)
{
    unsigned int start = stem_len;
    while (start > 0 && !cmi_is_separator(stem[start - 1u]))
        start--;
    unsigned int name_len = stem_len - start;
    if (name_len != 6u)
        return 0;
    const char *name = stem + start;
    if (cmi_lower(name[0]) != 't' || cmi_lower(name[1]) != 'e' || cmi_lower(name[2]) != 'r' ||
        cmi_lower(name[3]) != 'm' || name[4] != '_')
        return 0;
    return name[5] >= '1' && name[5] <= '8';
}

// Strips a trailing _sm/_variant/_film/_clip suffix from a stem if present, returning the base stem length or 0.
static unsigned int cmi_strip_variant_suffix(const char *stem, unsigned int stem_len)
{
    for (int i = 0; i < 4; i++) {
        unsigned int suffix_len = cmi_strlen(k_cmi_variant_suffixes[i]);
        if (stem_len > suffix_len && cmi_ends_with_ci(stem, stem_len, k_cmi_variant_suffixes[i]) &&
            !cmi_is_separator(stem[stem_len - suffix_len - 1u])) {
            return stem_len - suffix_len;
        }
    }
    return 0;
}

static int cmi_emit_candidate(int attempt, int *slot, const char *stem, unsigned int stem_len, const char *ext,
                              int suppress_errors, int is_raw, char *out_path, unsigned int out_capacity,
                              int *out_suppress_errors, int *out_is_raw)
{
    unsigned int ext_len = cmi_strlen(ext);
    // Skip candidates that do not fit in out_capacity instead of stopping enumeration early.
    if (stem_len + ext_len + 1u > out_capacity)
        return 0;
    if (attempt == (*slot)++) {
        if (!cmi_copy_stem_ext(stem, stem_len, ext, out_path, out_capacity))
            return 0;
        if (out_suppress_errors != 0)
            *out_suppress_errors = suppress_errors;
        if (out_is_raw != 0)
            *out_is_raw = is_raw;
        return 1;
    }
    return 0;
}

PORT_MS_ABI int port_custom_map_image_has_raw_extension(const char *path)
{
    if (path == 0)
        return 0;
    unsigned int len = cmi_strlen(path);
    for (int i = 0; i < 3; i++) {
        unsigned int ext_len = cmi_strlen(k_cmi_raw_exts[i]);
        if (len > ext_len && cmi_ends_with_ci(path, len, k_cmi_raw_exts[i]) &&
            !cmi_is_separator(path[len - ext_len - 1u]))
            return 1;
    }
    return 0;
}

PORT_MS_ABI int port_custom_map_image_candidate_path(
    const char *orig_path, int attempt, char *out_path, unsigned int out_capacity,
    int *out_suppress_errors, int *out_is_raw)
{
    if (orig_path == 0 || out_path == 0 || out_capacity == 0 || attempt < 0)
        return 0;

    unsigned int orig_len = cmi_strlen(orig_path);
    int is_blf = orig_len > 4u && cmi_ends_with_ci(orig_path, orig_len, ".blf") &&
                 !cmi_is_separator(orig_path[orig_len - 5u]);

    // Non-.blf paths and retail terminal images (term_1..term_8) keep the original path only.
    if (!is_blf || cmi_is_terminal_stem(orig_path, orig_len - 4u)) {
        if (attempt != 0)
            return 0;
        if (!cmi_copy_stem_ext(orig_path, orig_len, "", out_path, out_capacity))
            return 0;
        if (out_suppress_errors != 0)
            *out_suppress_errors = 0;
        if (out_is_raw != 0)
            *out_is_raw = 0;
        return 1;
    }

    unsigned int stem_len = orig_len - 4u;
    unsigned int base_stem_len = cmi_strip_variant_suffix(orig_path, stem_len);
    int has_base_candidate = 0;
    if (base_stem_len > 0) {
        for (int i = 0; i < 3; i++) {
            if (base_stem_len + cmi_strlen(k_cmi_raw_exts[i]) + 1u <= out_capacity) {
                has_base_candidate = 1;
                break;
            }
        }
    }

    int slot = 0;

    // 1. Try .png, .jpg, .jpeg for the exact requested stem.
    for (int i = 0; i < 3; i++) {
        if (cmi_emit_candidate(attempt, &slot, orig_path, stem_len, k_cmi_raw_exts[i], 1, 1,
                               out_path, out_capacity, out_suppress_errors, out_is_raw))
            return 1;
    }

    // 2. Fall back to the retail .blf file.
    if (cmi_emit_candidate(attempt, &slot, orig_path, orig_len, "", has_base_candidate ? 1 : 0, 0,
                           out_path, out_capacity, out_suppress_errors, out_is_raw))
        return 1;

    // 3. If a suffixed variant (_sm/_variant/_film/_clip) was missing, fall back to the base .png/.jpg/.jpeg image.
    if (base_stem_len > 0) {
        for (int i = 0; i < 3; i++) {
            if (cmi_emit_candidate(attempt, &slot, orig_path, base_stem_len, k_cmi_raw_exts[i], 1, 1,
                                   out_path, out_capacity, out_suppress_errors, out_is_raw))
                return 1;
        }
    }

    return 0;
}

static unsigned int cmi_be32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static unsigned int cmi_be16(const unsigned char *p)
{
    return ((unsigned int)p[0] << 8) | (unsigned int)p[1];
}

// Parses PNG IHDR or JPEG SOF dimensions without allocating or decoding pixel data.
// Returns 1 if valid and within 1920x1080, -1 if valid header but exceeds 1920x1080, or 0 if invalid/unrecognized.
PORT_MS_ABI int port_custom_map_image_check_raw_image(
    const void *data, unsigned int size, unsigned int *out_width, unsigned int *out_height)
{
    if (out_width != 0)
        *out_width = 0;
    if (out_height != 0)
        *out_height = 0;
    if (data == 0)
        return 0;

    const unsigned char *bytes = (const unsigned char *)data;
    unsigned int width = 0, height = 0;
    int parsed = 0;

    static const unsigned char k_png_sig[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
    if (size >= 33u) {
        int png_match = 1;
        for (unsigned int i = 0; i < 8u; i++) {
            if (bytes[i] != k_png_sig[i]) {
                png_match = 0;
                break;
            }
        }
        if (png_match) {
            if (cmi_be32(bytes + 8u) != 13u || bytes[12] != 'I' || bytes[13] != 'H' ||
                bytes[14] != 'D' || bytes[15] != 'R')
                return 0;
            width = cmi_be32(bytes + 16u);
            height = cmi_be32(bytes + 20u);
            parsed = 1;
        }
    }

    if (!parsed && size >= 4u && bytes[0] == 0xFFu && bytes[1] == 0xD8u && bytes[2] == 0xFFu) {
        unsigned int pos = 2u;
        while (pos < size) {
            if (bytes[pos] != 0xFFu)
                return 0;
            while (pos < size && bytes[pos] == 0xFFu)
                pos++;
            if (pos >= size)
                return 0;
            unsigned int marker = bytes[pos++];
            if (marker == 0x00u || marker == 0xD9u || marker == 0xDAu)
                return 0;
            if (marker == 0x01u || (marker >= 0xD0u && marker <= 0xD8u))
                continue;
            if (pos + 2u > size)
                return 0;
            unsigned int seg_len = cmi_be16(bytes + pos);
            if (seg_len < 2u || seg_len > size - pos)
                return 0;
            if (marker >= 0xC0u && marker <= 0xCFu &&
                marker != 0xC4u && marker != 0xC8u && marker != 0xCCu) {
                if (seg_len < 7u)
                    return 0;
                height = cmi_be16(bytes + pos + 3u);
                width = cmi_be16(bytes + pos + 5u);
                parsed = 1;
                break;
            }
            pos += seg_len;
        }
    }

    if (!parsed || width == 0u || height == 0u)
        return 0;
    if (out_width != 0)
        *out_width = width;
    if (out_height != 0)
        *out_height = height;
    if (width > PORT_CMI_MAX_WIDTH || height > PORT_CMI_MAX_HEIGHT)
        return -1;
    return 1;
}

static void cmi_write_uint(unsigned int value)
{
    char buf[16];
    unsigned int pos = 0;
    if (value == 0u) {
        buf[pos++] = '0';
    } else {
        char rev[16];
        unsigned int r = 0;
        while (value > 0u && r < sizeof(rev)) {
            rev[r++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
        while (r > 0u)
            buf[pos++] = rev[--r];
    }
    buf[pos] = '\0';
    port_write_error(buf);
}

PORT_MS_ABI void port_custom_map_image_log_failure(
    const char *path, const char *reason, unsigned int detail_a, unsigned int detail_b)
{
    port_write_error("modded maps: map image ");
    port_write_error(reason != 0 ? reason : "failed");
    if (detail_a > 0u && detail_b > 0u) {
        port_write_error(" (");
        cmi_write_uint(detail_a);
        port_write_error("x");
        cmi_write_uint(detail_b);
        port_write_error(", max ");
        cmi_write_uint(PORT_CMI_MAX_WIDTH);
        port_write_error("x");
        cmi_write_uint(PORT_CMI_MAX_HEIGHT);
        port_write_error(")");
    } else if (detail_a > 0u) {
        port_write_error(" (");
        cmi_write_uint(detail_a);
        port_write_error(" bytes)");
    }
    if (path != 0 && path[0] != '\0') {
        port_write_error(": ");
        port_write_error(path);
    }
    port_write_error("\n");
}
