// The 'mapv' chunk is the fixed Xbox memory layout, not the compressed network 'mvar'.
// Keep the conversion independent of host packing, alignment and floating-point rules.
#include "forge_blf.h"
#include "../runtime/port_abi.h"
#include "../../../include/saved_games/console_saved_content.h"

enum {
    k_content = 0x30, k_map = 0x138,
    k_objects = 0x130, k_object_size = 0x54, k_object_count = 640,
    k_starts = k_objects + k_object_count * k_object_size,
    k_quotas = k_starts + 14 * 2, k_quota_size = 12, k_quota_count = 256,
    k_simulation = k_quotas + k_quota_count * k_quota_size
};
_Static_assert(PORT_FORGE_VARIANT + k_simulation + 80 * 4 + 4 == PORT_FORGE_FOOTER, "mapv layout");

static unsigned int get16(const unsigned char *p)
{
    return p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int get32(const unsigned char *p)
{
    return get16(p) | (get16(p + 2) << 16);
}

static void swap_fields(unsigned char *p, int width, int count)
{
    for (int i = 0; i < count; ++i, p += width)
        for (int j = 0; j < width / 2; ++j) {
            unsigned char first = p[j];
            p[j] = p[width - 1 - j];
            p[width - 1 - j] = first;
        }
}

static void swap_chunk(unsigned char *p)
{
    swap_fields(p, 4, 2);     // tag, length
    swap_fields(p + 8, 2, 2); // major and minor versions
}

// s_saved_game_item_metadata_packed. The author and description are byte strings.
static void swap_metadata(unsigned char *p)
{
    swap_fields(p, 8, 1);
    swap_fields(p + 8, 2, 16); // UTF-16 name
    swap_fields(p + 0xb8, 4, 1);
    swap_fields(p + 0xc0, 8, 3);
    swap_fields(p + 0xd8, 4, 5);
    swap_fields(p + 0xec, 2, 2);
    swap_fields(p + 0xf0, 8, 1);
}

static void swap_header(unsigned char *file)
{
    swap_chunk(file);
    swap_fields(file + 12, 2, 1); // byte-order marker
    swap_chunk(file + k_content);
    swap_fields(file + k_content + 12, 2, 2);
    swap_metadata(file + PORT_FORGE_METADATA);
    swap_chunk(file + k_map); // followed by four bytes of alignment
}

static void swap_variant(unsigned char *v)
{
    swap_metadata(v); // The embedded metadata has its own unique ID.
    swap_fields(v + 0xf8, 2, 4);  // version and counts
    swap_fields(v + 0x100, 4, 10); // map, world bounds, engine subtype, budgets
    swap_fields(v + 0x12c, 4, 1);  // original map signature
    for (int i = 0; i < k_object_count; ++i) {
        unsigned char *o = v + k_objects + i * k_object_size;
        swap_fields(o, 2, 2);        // placement flags and reuse timeout
        swap_fields(o + 4, 4, 13);   // indices, position, axes, parent ID
        swap_fields(o + 0x38, 2, 1); // parent origin BSP (type/source are bytes)
        swap_fields(o + 0x3c, 2, 1); // engine flags (the next six fields are bytes)
        swap_fields(o + 0x44, 4, 4); // boundary dimensions
    }
    swap_fields(v + k_starts, 2, 14);
    for (int i = 0; i < k_quota_count; ++i) {
        unsigned char *q = v + k_quotas + i * k_quota_size;
        swap_fields(q, 4, 1);     // object definition
        swap_fields(q + 8, 4, 1); // price
    }
    swap_fields(v + k_simulation, 4, 80);
}

static void swap_file(unsigned char *file)
{
    swap_header(file);
    swap_variant(file + PORT_FORGE_VARIANT);
    swap_chunk(file + PORT_FORGE_FOOTER);
    swap_fields(file + PORT_FORGE_FOOTER + 12, 4, 1);
}

static int chunk(const unsigned char *p, const char *tag, unsigned int length, int major, int minor)
{
    return p[3] == tag[0] && p[2] == tag[1] && p[1] == tag[2] && p[0] == tag[3] &&
        get32(p + 4) == length && get16(p + 8) == (unsigned int)major && get16(p + 10) == (unsigned int)minor;
}

static int terminated(const unsigned char *p, int width, int count)
{
    for (int i = 0; i < count; ++i, p += width)
        if (!p[0] && (width == 1 || !p[1]))
            return 1;
    return 0;
}

static int metadata_valid(const unsigned char *m)
{
    return get32(m + 0xb8) == 10 && m[0xbc] <= 1 && get32(m + 0xe4) < 11 &&
        terminated(m + 8, 2, 16) &&
        terminated(m + 0x28, 1, 128) && terminated(m + 0xa8, 1, 16);
}

static int header_valid(const unsigned char *file)
{
    return chunk(file, "_blf", 0x30, 1, 2) && get16(file + 12) == 0xfffe &&
        chunk(file + k_content, "chdr", 0x108, 9, 2) && metadata_valid(file + PORT_FORGE_METADATA) &&
        chunk(file + k_map, "mapv", 0xe0a0, 12, 1);
}

int port_forge_blf_header(const unsigned char *prefix, unsigned int size, void *metadata)
{
    unsigned char header[PORT_FORGE_VARIANT];
    if (!prefix || size < sizeof(header) || !metadata)
        return 0;
    __builtin_memcpy(header, prefix, sizeof(header));
    if (get16(header + 12) == 0xfeff)
        swap_header(header);
    if (!header_valid(header))
        return 0;
    __builtin_memcpy(metadata, header + PORT_FORGE_METADATA, PORT_FORGE_METADATA_SIZE);
    return 1;
}

// Game variants and screenshots share the map's header, metadata and byte order. Unlike a map they may
// carry an author chunk, and a file-share variant can end at byte 953 with no C++ structure padding.
// Walk the actual bytes. A malformed file must not be scanned as a fixed-size game structure.
static int console_blf_scan(const unsigned char *file, unsigned int size, port_console_blf *layout)
{
    if (!file || size < 0x30 || get16(file + 12) != 0xfeff)
        return 0;
    port_console_blf found = {0};
    for (unsigned int at = 0; size - at >= 12;) {
        const unsigned char *p = file + at;
        const unsigned int length = __builtin_bswap32(get32(p + 4));
        const unsigned int major = __builtin_bswap16((unsigned short)get16(p + 8));
        if (length < 12 || length > size - at)
            return 0;
        if (at == 0) {
            if (__builtin_memcmp(p, "_blf", 4) || major != 1 || length != 0x30)
                return 0;
        } else if (!__builtin_memcmp(p, "athr", 4) && major == 3 && !found.author && !found.payload) {
            if (length != 0x50)
                return 0;
            found.author = at;
        } else if (!__builtin_memcmp(p, "chdr", 4) && major == 9 && !found.content) {
            if (length != 0x108)
                return 0;
            const unsigned char *metadata = p + 16;
            const unsigned int type = __builtin_bswap32(get32(metadata + 0xb8));
            found.screenshot = type == 13;
            if ((!found.screenshot && (type < 1 || type > 9)) || metadata[0xbc] > 1 ||
                !terminated(metadata + 8, 2, 16) || !terminated(metadata + 0x28, 1, 128) ||
                !terminated(metadata + 0xa8, 1, 16))
                return 0;
            if (!layout)
                return 1; // Prefix only. A complete inspection also requires the payload and footer below.
            found.content = at;
        } else if (found.content && !found.payload) {
            if (found.screenshot) {
                if (__builtin_memcmp(p, "scnd", 4) || major != 1 || length <= 16 ||
                    __builtin_bswap32(get32(p + 12)) != length - 16)
                    return 0;
            } else if (__builtin_memcmp(p, "mpvr", 4) || major != 3 || length != 12 + 0x264) {
                return 0;
            }
            found.payload = at;
        } else if (found.payload && !__builtin_memcmp(p, "_eof", 4) && major == 1) {
            // The game's footer verifier reads four CRC bytes or a 256-byte authentication field.
            static const unsigned int lengths[] = {17, 21, 273, 273};
            if (length < 17 || p[16] >= 4 || length != lengths[p[16]])
                return 0;
            const unsigned int total = __builtin_bswap32(get32(p + 12));
            if (total != at && (total || p[16]))
                return 0;
            found.footer = at;
            found.end = at + length;
            for (unsigned int i = found.end; i < size; ++i)
                if (file[i])
                    return 0;
            *layout = found;
            return 1;
        } else {
            return 0;
        }
        at += length;
    }
    return 0;
}

int PORT_MS_ABI port_console_blf_candidate(const unsigned char *prefix, unsigned int size)
{
    return console_blf_scan(prefix, size, 0);
}

int PORT_MS_ABI port_console_blf_inspect(const unsigned char *file, unsigned int size, port_console_blf *layout)
{
    return layout && console_blf_scan(file, size, layout);
}

void PORT_MS_ABI port_console_blf_convert(unsigned char *file, const port_console_blf *layout)
{
    swap_chunk(file);
    swap_fields(file + 12, 2, 1);
    if (layout->author) {
        swap_chunk(file + layout->author);
        swap_fields(file + layout->author + 28, 8, 1); // build identifier
    }
    swap_chunk(file + layout->content);
    swap_fields(file + layout->content + 12, 2, 2);
    swap_metadata(file + layout->content + 16);
    swap_chunk(file + layout->payload);
    if (layout->screenshot)
        swap_fields(file + layout->payload + 12, 4, 1); // leave the JPEG untouched
    // The original footer covers the console byte order. Write a normal local save footer and zero any padding.
    unsigned char *footer = file + layout->footer;
    swap_chunk(footer);
    const unsigned int length = 17;
    __builtin_memcpy(footer + 4, &length, 4);
    __builtin_memcpy(footer + 12, &layout->footer, 4);
    __builtin_memset(footer + 16, 0, layout->end - layout->footer - 16);
}

static int finite_values(const unsigned char *p, int count)
{
    for (int i = 0; i < count; ++i, p += 4)
        if ((get32(p) & 0x7f800000u) == 0x7f800000u)
            return 0;
    return 1;
}

static int variant_valid(const unsigned char *v, unsigned int map_id)
{
    const unsigned int scenario = get16(v + 0xfa), objects = get16(v + 0xfc), quotas = get16(v + 0xfe);
    if (!metadata_valid(v) || get16(v + 0xf8) != 12 ||
        map_id != get32(v + 0x100) || v[0x129] > 1 ||
        scenario > objects || objects > k_object_count || quotas > k_quota_count ||
        !finite_values(v + 0x104, 6) || !finite_values(v + 0x120, 2))
        return 0;
    for (unsigned int i = 0; i < objects; ++i) {
        const unsigned char *o = v + k_objects + i * k_object_size;
        unsigned int quota = get32(o + 12);
        if (!(get16(o) & 0x3ff)) // empty slot
            continue;
        if ((quota != 0xffffffffu && quota >= quotas) || o[0x43] > 3 ||
            !finite_values(o + 0x10, 9) || !finite_values(o + 0x44, 4))
            return 0;
    }
    for (int i = 0; i < 14; ++i) {
        unsigned int start = get16(v + k_starts + i * 2);
        if (start != 0xffff && start > scenario)
            return 0;
    }
    for (unsigned int i = 0; i < quotas; ++i)
        if (!finite_values(v + k_quotas + i * k_quota_size + 8, 1))
            return 0;
    return 1;
}

static int file_valid(const unsigned char *file)
{
    const unsigned char *footer = file + PORT_FORGE_FOOTER;
    return header_valid(file) && chunk(footer, "_eof", 17, 1, 1) && !footer[16] &&
        (!get32(footer + 12) || get32(footer + 12) == PORT_FORGE_FOOTER) &&
        variant_valid(file + PORT_FORGE_VARIANT, get32(file + PORT_FORGE_METADATA + 0xe0));
}

int port_forge_blf_decode(unsigned char *file, unsigned int size)
{
    if (!file || size < PORT_FORGE_FILE_SIZE || size > PORT_FORGE_MAX_SIZE)
        return 0;
    const int xbox = get16(file + 12) == 0xfeff;
    // Only the old PC C++ struct has unspecified tail padding. Extra disk
    // padding on a loose Xbox file must be zero, never another chunk.
    for (unsigned int i = xbox ? PORT_FORGE_FILE_SIZE : PORT_FORGE_NATIVE_SIZE; i < size; ++i)
        if (file[i])
            return 0;
    if (xbox)
        swap_file(file);
    return file_valid(file);
}

int port_forge_blf_encode(unsigned char *file, unsigned int size)
{
    if (!file || size < PORT_FORGE_FILE_SIZE || size > PORT_FORGE_MAX_SIZE || !file_valid(file))
        return 0;
    swap_file(file);
    return 1;
}

void port_forge_blf_prepare_play(unsigned char *file)
{
    // c_map_variant::save_to can look up live objects to repair their axes.
    // Saved handles refer to the session that authored the map.
    unsigned char *v = file + PORT_FORGE_VARIANT;
    for (int i = 0; i < k_object_count; ++i)
        __builtin_memset(v + k_objects + i * k_object_size + 4, 0xff, 8);
    __builtin_memset(v + k_simulation, 0xff, 80 * 4);
}

// Convert a validated Xbox game variant or screenshot header for native catalogue
// reads. The caller handles mpvr engine data using game_variant_decode_blf.
void port_blam_native_header(unsigned char *file, unsigned int footer, int screenshot)
{
    swap_header(file);
    if (screenshot) {
        swap_fields(file + 324, 4, 1); // JPEG size
        swap_fields(file + 672, 4, 2); // game time and film storage after opaque camera data
        swap_chunk(file + 680);
        swap_fields(file + 692, 4, 1);
    }
    swap_chunk(file + footer);
    swap_fields(file + footer + 12, 4, 1);
}

// TU2 flmh 10.1. The outer file has already been checked by blam_unpack.
// Identifiers, flags, content digests and update bitstreams are byte arrays.
// Leave the embedded mpvr payload for game_variant_decode_blf on the game thread.
int port_blam_film_header(unsigned char *file, unsigned int footer)
{
    unsigned char *h = file + 392, *o = h + 0x118;
    swap_header(file); // includes athr
    swap_fields(file + 312 + 28, 8, 1); // athr build identifier
    swap_chunk(h);
    swap_fields(h + 0x30, 4, 5);
    swap_fields(h + 0x50, 4, 1);
    swap_fields(h + 0xf928, 4, 3);
    swap_chunk(file + 65524);
    swap_chunk(file + footer);
    swap_fields(file + footer + 12, 4, 1);
    swap_fields(o, 4, 1);
    swap_fields(o + 6, 2, 1);
    swap_fields(o + 8, 8, 1);
    swap_fields(o + 16, 4, 5);
    swap_fields(o + 0x128, 2, 1);
    swap_fields(o + 0x130, 2, 1);
    swap_fields(o + 0x134, 4, 2);
    swap_fields(o + 0x13c, 2, 3);
    swap_fields(o + 0x144, 4, 2);
    for (int i = 0; i < 4; ++i)
        swap_fields(o + 0x14c + 30 * i + 2, 2, 12);
    swap_fields(o + 0x1cc, 2, 1);
    swap_fields(o + 0x1d2, 2, 32);
    swap_fields(o + 0x214, 4, 5);
    swap_variant(o + 0x490);
    swap_fields(o + 0xe520, 4, 1);
    if (get32(o) != 2 || get32(o + 32) != get32(file + 288) ||
        !variant_valid(o + 0x490, get32(o + 32)) || get32(h + 0x50) > 60 ||
        get32(h + 0x30) != 5 || !terminated(h + 16, 1, 32) || !terminated(h + 152, 1, 128))
        return 0;
    for (int i = 0; i < 16; ++i) {
        unsigned char *player = o + 0xe590 + i * 0x128;
        unsigned char *client = player + 24, *host = client + 200;
        if (player[0] > 1 || player[1] > 1) return 0;
        swap_fields(player + 2, 2, 1);
        swap_fields(player + 4, 4, 1);
        swap_fields(client, 2, 16);
        swap_fields(client + 54, 2, 4);
        swap_fields(client + 64, 8, 1);
        swap_fields(client + 84, 4, 6);
        swap_fields(client + 116, 4, 3);
        swap_fields(client + 132, 4, 10);
        swap_fields(client + 174, 2, 1);
        swap_fields(client + 176, 4, 6);
        swap_fields(host, 2, 16);
        swap_fields(host + 32, 4, 2);
        swap_fields(host + 44, 4, 3);
        swap_fields(host + 60, 4, 3);
        if (player[0] && (!terminated(client, 2, 16) || !terminated(host, 2, 16)))
            return 0;
    }
    return 1;
}
