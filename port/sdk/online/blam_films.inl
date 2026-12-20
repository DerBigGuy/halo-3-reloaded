// flmd contains big-endian record lengths followed by network bitstreams.
// A 360 checkpoint is a compressed console memory image, never a PC save.
enum { film_data = 65536, film_header = 392, film_options = 672 };

static void blam_put_be(u8 *p, u32 value)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (u8)(value >> (24 - 8 * i));
}

static int film_updates(const blam_payload *p, u32 *start, u32 *first, u32 *count)
{
    const u8 *data = p->data, *h = data + film_header;
    if (p->size < film_data + 25 || blam_be(data + 320) != 0x30001 || blam_be(h + 8) != 0xa0001 ||
        blam_be(data + 65532) != 0x10001 || blam_be(data + film_options) != 2 ||
        h[144] > 1 || h[145] > 1 || h[146] > 1 || blam_be(h + 48) != 5)
        return 0;
    u32 end = p->size - 17, pos = film_data;
    if (h[145]) {
        if (end - pos < 24 || blam_be(data + pos) != 0x4000000c) return 0;
        u32 snapshot = blam_be(data + pos + 4);
        if (snapshot < 65540 || snapshot > end - pos - 24) return 0;
        pos += 16 + snapshot;
    }
    *start = pos;
    *first = blam_be(data + pos + 4);
    *count = 0;
    while (pos < end) {
        if (end - pos < 8) return 0;
        u32 size = blam_be(data + pos);
        if (size < 16 || size > 65536 || size > end - pos - 4 ||
            blam_be(data + pos + 4) != *first + *count) return 0;
        pos += 4 + size;
        ++*count;
    }
    return *count == blam_be(h + 0xf92c) && *first < 0x1000000;
}

// Rebuild a clip's lead-in from the same recording, stopping at the first
// update in the clip. Preserve its own camera data from that point forward.
static int film_parent(const blam_file *file, const blam_payload *clip, u32 first,
                       u32 count, blam_payload *parent, u32 *prefix)
{
    blam_page related;
    if (!blam_query(0, 1, "", file->id, &related)) return 0;
    for (u32 i = 0; i < related.count; ++i) {
        const blam_file *f = &related.files[i];
        if (f->type != 11 || !blam_download(f, parent)) continue;
        u32 pos, base, ticks;
        if (film_updates(parent, &pos, &base, &ticks) && pos == film_data && !base &&
            !parent->data[film_header + 146] && ticks >= first + count &&
            !__builtin_memcmp(parent->data + film_options, clip->data + film_options, 36) &&
            !__builtin_memcmp(parent->data + film_header + 80, clip->data + film_header + 80, 64) &&
            // Rules, map, machines and starting roster must match, even if
            // another perspective was published under the same game ID.
            !__builtin_memcmp(parent->data + film_options + 0x228, clip->data + film_options + 0x228, 0xf810 - 0x228) &&
            !__builtin_memcmp(parent->data + 304, clip->data + 304, 8)) {
            for (u32 j = 0; j < first; ++j) pos += 4 + blam_be(parent->data + pos);
            *prefix = pos - film_data;
            return 1;
        }
        blam_release(parent);
    }
    return 0;
}

int blam_prepare_film(const blam_file *file, blam_payload *p)
{
    u32 start, first, count, prefix = 0;
    if (!film_updates(p, &start, &first, &count)) return 0;
    const int clip = file->type == 12;
    const u8 *h = p->data + film_header;
    if (clip != h[146] || (!clip && (first || h[145]))) return 0;
    u32 cue = blam_be(h + 0xf930);
    if (clip && (cue >= count || !h[145] || blam_be(p->data + film_data + 12) != first))
        return 0;
    blam_payload parent = {0};
    if (first && !film_parent(file, p, first, count, &parent, &prefix)) return 0;
    u32 tail = p->size - start - 17;
    u32 footer = film_data + prefix + tail;
    u32 capacity = (footer + 17 + 4095) & ~4095u;
    if (capacity > blam_size_limit(file)) {
        blam_release(&parent);
        return 0;
    }
    u8 *data = lan_host_pages_alloc(capacity);
    if (!data) {
        blam_release(&parent);
        return 0;
    }
    __builtin_memcpy(data, p->data, film_header);
    __builtin_memcpy(data + film_header, (parent.data ? parent.data : p->data) + film_header,
                     film_data - film_header + prefix);
    blam_release(&parent);
    __builtin_memcpy(data + film_data + prefix, p->data + start, tail + 17);
    __builtin_memset(data + footer + 17, 0, capacity - footer - 17);
    // Replay from a fresh multiplayer start. Theater seeks to the original
    // cue using its playback timer. No Xbox snapshot enters the native loader.
    data[film_header + 145] = data[film_header + 146] = 0;
    __builtin_memset(data + film_options + 0x130, 0, 12);
    data[film_options + 0x132] = 1;
    blam_put_be(data + film_header + 0xf92c, first + count);
    blam_put_be(data + film_header + 0xf930, clip ? first + cue : 0xffffffffu);
    blam_put_be(data + 65528, footer - 65524);
    blam_put_be(data + footer + 12, footer);
    blam_put_be(data + 268, capacity);
    for (u32 pos = film_data; pos < footer;) {
        u32 size = blam_be(data + pos);
        __builtin_memcpy(data + pos, &size, 4);
        pos += size + 4;
    }
    if (!port_blam_film_header(data, footer)) {
        lan_host_pages_free(data, capacity);
        return 0;
    }
    blam_release(p);
    p->data = data;
    p->capacity = p->size = capacity;
    return 1;
}
