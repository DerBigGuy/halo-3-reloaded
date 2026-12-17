#ifndef ANIMATIONS_ANIMATION_CODEC_BOUNDS_H
#define ANIMATIONS_ANIMATION_CODEC_BOUNDS_H

// PC resource conversion and pose sampling must agree on the byte ranges.
// The codec and channel counts are single bytes, even in a disc-order header.
// Read offsets in the input order without relying on alignment or host ABI.
namespace animation_codec_bounds
{
struct failure
{
    const char *field;
    unsigned value;

    bool reject(const char *name, unsigned bad_value)
    {
        field = name;
        value = bad_value;
        return false;
    }
};

// Only the loader needs the spans. Build both sections before changing any bytes.
struct conversion
{
    struct span { unsigned offset, bytes, unit; };
    span spans[10]; // header and up to three tables, three time arrays and three value arrays
    unsigned count;
};

struct section
{
    const unsigned char *data;
    unsigned bytes;
    bool big_endian;

    unsigned word(unsigned offset) const
    {
        const unsigned char *p = data + offset;
        if (big_endian)
            return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
        return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
    }

    bool range(unsigned offset, unsigned count, unsigned stride, unsigned unit,
        const char *field, failure &error, conversion *plan) const
    {
        if (!count) return true; // empty channels can have sentinel offsets
        if (offset > bytes || (unsigned long long)count * stride > bytes - offset)
            return error.reject(field, offset);
        if (plan)
            plan->spans[plan->count++] = { offset, count * stride, unit };
        return true;
    }

    // Full-frame codecs store an array per channel starting at +32. Keyframe
    // codecs use three channel tables (+48 for rotations) and separate arrays
    // of times and values. All offsets are relative to the section header.
    bool validate(unsigned frames, failure &error, conversion *plan = 0) const
    {
        if (plan) plan->count = 0;
        if (!bytes) return true;
        if (!data || bytes < 12) return error.reject("header", bytes);
        const unsigned codec = data[0];
        if (!codec || codec > 8) return error.reject("codec", codec);
        const bool keyed = codec >= 4 && codec <= 7;
        const unsigned start = keyed ? 48u : 32u;
        if (bytes < start) return error.reject("header", bytes);
        if (plan) plan->spans[plan->count++] = { 4, keyed ? 40u : 28u, 4 };

        for (unsigned component = 0; component < 3; ++component) {
            const unsigned channels = data[1 + component];
            if (!channels) continue;
            const char *field = component == 0 ? "rotation" : component == 1 ? "translation" : "scale";
            const unsigned offset = component == 0 ? start : word(8 + component * 4);
            if (offset < start) return error.reject(field, offset);
            if (keyed) {
                if (!range(offset, channels, 4, 4, field, error, plan)) return false;
                const unsigned times = word(20 + component * 4);
                const unsigned values = word(32 + component * 4);
                const unsigned time_size = codec == 4 || codec == 6 ? 1u : 2u;
                if (times < start || times > bytes) return error.reject(field, times);
                if (values < start) return error.reject(field, values);
                unsigned keys = 0;
                for (unsigned i = 0; i < channels; ++i) {
                    const unsigned entry = word(offset + i * 4);
                    const unsigned count = entry & 0xfffu;
                    const unsigned end = (entry >> 12) + count;
                    if (!count || end > (bytes - times) / time_size)
                        return error.reject("keys", entry);
                    // The integer-frame decoder reads the next key whenever
                    // the requested frame lies past the key it just found.
                    const unsigned char *last = data + times + (end - 1u) * time_size;
                    unsigned frame = last[0];
                    if (time_size == 2)
                        frame = big_endian ? (frame << 8) | last[1] : frame | ((unsigned)last[1] << 8);
                    if (frame + 1u < frames) return error.reject("last_key", frame);
                    if (end > keys) keys = end;
                }
                if (!range(times, keys, time_size, time_size, field, error, plan) ||
                    !range(values, keys, component == 0 ? 8u : component == 1 ? 12u : 4u,
                        component == 0 ? 2u : 4u, field, error, plan)) return false;
                continue;
            }

            // Static data has one packed key per channel. Its stride fields are padding.
            const bool packed = component == 0 && (codec == 1 || codec == 3);
            const unsigned sample = component == 0 ? (packed ? 8u : 16u) : component == 1 ? 12u : 4u;
            const unsigned stride = codec == 1 ? sample : word(20 + component * 4);
            const unsigned samples = codec == 1 ? 1u : frames;
            if (!samples || samples > stride / sample || (stride & (packed ? 7u : 3u)))
                return error.reject(field, stride);
            if (!range(offset, channels, stride, packed ? 2u : 4u, field, error, plan)) {
                if (codec != 1 && offset <= bytes) error.value = stride;
                return false;
            }
        }
        return true;
    }

    // The decoder advances a channel for each set bit, even when the node
    // isn't requested. Bound all three masks before writing the first pose.
    bool validate_pose(unsigned frames, unsigned nodes, const unsigned char *flags,
        unsigned flag_bytes, failure &error) const
    {
        if (!bytes) return true;
        if (!validate(frames, error)) return false;
        const unsigned words = (nodes + 31u) / 32u;
        if (nodes > 255 || !flags || words * 12u > flag_bytes)
            return error.reject("flags", flag_bytes);
        const section masks = {flags, flag_bytes, false};
        for (unsigned component = 0; component < 3; ++component) {
            unsigned channels = 0;
            for (unsigned i = 0; i < words; ++i) {
                unsigned bits = masks.word(4u * (component * words + i));
                if (i + 1 == words && (nodes & 31u))
                    bits &= (1u << (nodes & 31u)) - 1u;
                channels += __builtin_popcount(bits);
            }
            if (channels > data[1 + component]) return error.reject("channels", channels);
        }
        return true;
    }
};
}

#endif
