// CPU-only. See platform_compatibility.py for the production methods under test.
#include <xtl.h>
#ifndef HALO3_64BIT
#include "game/game_options.h"
#include "game/game_engine_slayer.h"
#include "platform/variant_layout.h"
static_assert(variant_layout::k_shift == 0 && offsetof(c_game_variant, flags) == 260);
static_assert(offsetof(c_game_engine_slayer_variant, m_score_to_win) == 432);
#else
#include "variant.inl"
#include "saved_games/saved_film_recording_types.h"
#include "saved_games/saved_film_work_types.h"
#include "markers.inl"

extern "C" int printf(const char *, ...);
#define CHECK(x) do { if (!(x)) { printf("Failed at line %d: %s\n", __LINE__, #x); return false; } } while (0)
static_assert(variant_layout::k_shift == 4 && offsetof(c_game_variant, flags) == 264);
static_assert(offsetof(c_game_engine_slayer_variant, m_score_to_win) == 436);

// Stand-ins for engine dispatch, text cleanup and the digest. Observe every
// byte supplied to the hash, without depending on a particular hash function.
static char hash_input[604];
static bool hashed;
bool security_calculate_hash(const char *data, unsigned long size, bool salted, s_network_http_request_hash *hash)
{
    hashed = !salted && size == sizeof(hash_input);
    if (hashed)
        memcpy(hash_input, data, size);
    memset(hash, 0, sizeof(*hash));
    return hashed;
}

void c_game_variant::recreate_variant_vtable_for_game_engine_index(e_game_engine_type engine)
{
    engine_type = engine;
    memset(variant_storage, 0x53, sizeof(void *));
}

extern "C" void game_engine_variant_set_metadata(void *v, const s_saved_game_item_metadata_packed *metadata)
{
    memcpy(&((c_game_engine_base_variant *)v)->m_metadata, metadata, sizeof(*metadata));
}

// Exercise the real session envelope and bitstream with a single byte as
// the mode-specific body, so a one-byte packet runs out during decode.
long c_game_engine_base_variant::get_game_engine_name_string_id() const { return 0; }
long c_game_engine_base_variant::get_game_engine_default_description_string_id() const { return 0; }
void c_game_engine_base_variant::initialize() {}
void c_game_engine_base_variant::validate() {}
bool c_game_engine_base_variant::can_be_cast_to(e_game_engine_type, const void **) const { return false; }
void c_game_engine_base_variant::custom_team_score_stats(long, long, long) const {}
void c_game_engine_base_variant::encode(c_bitstream *packet) const { packet->write_integer("body", m_checksum, 8); }
void c_game_engine_base_variant::decode(c_bitstream *packet) { m_checksum = packet->read_integer("body", 8); }

void c_game_variant::set_game_engine_index(e_game_engine_type engine)
{
    engine_type = engine;
    new (variant_storage) c_game_engine_base_variant();
}

static bool check_packet(int engine, int prefix)
{
    c_game_variant source, dest;
    source.set_game_engine_index((e_game_engine_type)engine);
    source.m_checksum = 0xab;
    unsigned char bytes[16] = {};
    c_bitstream packet = {};
    packet.set_data(bytes, sizeof(bytes));
    packet.begin_writing();
    for (int i = 0; i < prefix; ++i) packet.write_integer("prefix", 0, 1);
    source.encode(&packet);
    packet.finish_writing(0);
    if (!prefix) {
        CHECK(bytes[0] == (engine ? (engine << 4) + 10 : 0));
        CHECK(bytes[1] == (engine ? 0xb0 : 0));
    }
    dest.m_checksum = 77;
    const int length = (prefix + 12 + 7) / 8;
    for (int size = length - 1; size <= length; ++size) {
        packet.set_data(bytes, size);
        packet.begin_reading();
        for (int i = 0; i < prefix; ++i) packet.read_integer("prefix", 1);
        const bool valid = size == length && engine >= 1 && engine < k_game_engine_type_count;
        CHECK(game_variant_decode(&dest, &packet) == valid);
        CHECK(dest.m_checksum == (valid ? 0xab : 77) && dest.engine_type == (valid ? engine : 0));
    }
    return true;
}

static bool check_rules(int engine, int span)
{
    c_game_variant source, decoded;
    source.engine_type = engine;
    memset(source.variant_storage, 0x35, sizeof(source.variant_storage));
    source.file_type = game_engine_index_to_saved_game_file_type((e_game_engine_type)engine);
    source.game_engine_type = engine;
    source.m_checksum = 0x12345678;
    source.flags = 1;
    if (engine == _game_engine_slayer)
        source.get_slayer_variant_writeable()->m_score_to_win = 25;
    source.get_active_variant_writeable()->set_built_in(false);
    s_blf_game_variant_payload disk;
    game_variant_encode_blf(&disk, &source);
    CHECK(disk.engine_type == engine && !disk.reserved_vtable_slot && disk.engine_data[252] == 1);
    if (engine == _game_engine_slayer)
        CHECK(disk.engine_data[428] == 25 && !disk.engine_data[429]);
    CHECK(!memcmp(disk.engine_data, source.variant_storage + 8, span - 4));
    for (int i = span - 4; i < 604; ++i)
        CHECK(!disk.engine_data[i]);
    game_variant_set_from(&decoded, &source);
    CHECK(source.is_equal_to(&decoded) && decoded.variant_storage[0] == 0x53);
    game_variant_set_from(&decoded, &decoded);
    CHECK(source.is_equal_to(&decoded));
    c_game_variant *copies[] = { &source, &decoded };
    for (auto variant : copies) {
        hashed = false;
        game_variant_compute_unique_id(variant);
        CHECK(hashed && !memcmp(hash_input, disk.engine_data, sizeof(hash_input)));
    }
    auto *built_in = source.get_active_variant_writeable();
    built_in->set_built_in(true);
    built_in->m_metadata.date = 123;
    game_variant_compute_unique_id(&source);
    char normalized[604];
    memcpy(normalized, hash_input, sizeof(normalized));
    built_in->m_metadata.date = 456;
    game_variant_compute_unique_id(&source);
    CHECK(hashed && !memcmp(normalized, hash_input, sizeof(normalized)));
    CHECK(source.get_active_variant()->m_metadata.date == 456);
    const char *payload = (const char *)&disk;
    CHECK(!game_variant_decode_blf(payload, sizeof(disk) - 1, false, &decoded));
    CHECK(!game_variant_decode_blf(payload, sizeof(disk) + 1, false, &decoded));
    if (!engine)
        return !game_variant_decode_blf(payload, sizeof(disk), false, &decoded);
    CHECK(game_variant_decode_blf(payload, sizeof(disk), false, &decoded));
    CHECK(decoded.m_checksum == 0x12345678 && decoded.flags == 1 && decoded.variant_storage[0] == 0x53);
    c_game_variant legacy;
    game_variant_set_from(&legacy, &decoded);
    memset(legacy.variant_storage, 0x61, 8);
    CHECK(game_variant_decode_blf((const char *)&legacy, sizeof(legacy), false, &decoded));
    CHECK(legacy.is_equal_to(&decoded) && decoded.variant_storage[0] == 0x53);

    // Swapping must preserve built-in presets. An actual metadata edit below
    // should convert the preset to a custom variant.
    const unsigned short flag_words[] = { legacy.base_variant_flags, 1 };
    for (unsigned short flags : flag_words) {
        legacy.base_variant_flags = decoded.base_variant_flags = flags;
        game_options_blf_swap_variant(&decoded);
        CHECK(decoded.base_variant_flags == (unsigned short)((flags << 8) | (flags >> 8)));
        game_variant_encode_blf(&disk, &decoded);
        game_options_blf_swap(disk.engine_type);
        CHECK((unsigned char)disk.engine_data[0] == 0x12 && (unsigned char)disk.engine_data[3] == 0x78);
        if (engine == _game_engine_slayer)
            CHECK(!disk.engine_data[428] && disk.engine_data[429] == 25);
        CHECK(game_variant_decode_blf(payload, sizeof(disk), true, &decoded));
        CHECK(legacy.is_equal_to(&decoded));
    }
    CHECK(decoded.get_active_variant()->get_built_in());

    s_saved_game_item_metadata_packed metadata = {};
    metadata.unique_id = 12345;
    metadata.file_type = decoded.file_type;
    metadata.game_engine_type = engine;
    c_game_variant before = legacy;
    char *raw = (char *)&legacy;
    CHECK(!saved_game_files_update_blf_rules(raw, sizeof(legacy) - 1, &metadata));
    metadata.game_engine_type = 0;
    CHECK(!saved_game_files_update_blf_rules(raw, sizeof(legacy), &metadata));
    CHECK(!memcmp(&before, raw, sizeof(before)));
    metadata.game_engine_type = engine;
    CHECK(saved_game_files_update_blf_rules(raw, sizeof(legacy), &metadata));
    CHECK(!memcmp(raw + 4, "\0\0\0\0", 4));
    CHECK(game_variant_decode_blf(raw, sizeof(legacy), false, &decoded));
    CHECK(decoded.unique_id == 12345 && decoded.game_engine_type == engine && decoded.has_teams());
    CHECK(!decoded.get_active_variant()->get_built_in());
    if (engine == _game_engine_slayer)
        CHECK(decoded.get_slayer_variant_writeable()->m_score_to_win == 25);
    game_variant_set_from(&legacy, &decoded);
    decoded.flags ^= 1;
    CHECK(!legacy.is_equal_to(&decoded));
    disk.engine_type = k_game_engine_type_count;
    CHECK(!game_variant_decode_blf(payload, sizeof(disk), false, &decoded));
    return true;
}

static bool check_film()
{
    static_assert(sizeof(s_blf_saved_film) == 0x10000);
    constexpr size_t options = sizeof(s_blffile_saved_game_file) + sizeof(s_blf_chunk_author)
        + offsetof(s_blf_chunk_saved_film_header, options);
    constexpr size_t offset = options + offsetof(game_options, game_variant);
    constexpr size_t slot = offset + 4;
    alignas(c_game_variant) static char film[sizeof(s_blf_saved_film)], data[sizeof(film)];
    auto *rules = new (film + offset) c_game_variant;
    memset(film, 0x4a, sizeof(film));
    long written = 0;
    auto sink = [&](const void *p, long count) {
        memcpy(data + written, p, count);
        written += count;
        return true;
    };
    CHECK(variant_layout::write_film_header(film, sizeof(film), *rules, sink));
    CHECK(written == sizeof(film));
    for (long i = 0; i < written; ++i) {
        CHECK(film[i] == 0x4a);
        CHECK(data[i] == (i >= slot && i < slot + 8 ? 0 : 0x4a));
    }
    for (int fail = 1; fail <= 3; ++fail) {
        int calls = 0;
        CHECK(!variant_layout::write_film_header(film, sizeof(film), *rules,
            [&](const void *, long) { return ++calls != fail; }));
        CHECK(calls == fail);
    }
    return true;
}

static bool check_checkpoints()
{
    s_saved_film_work_entry entries[16] = {};
    for (int i = 0; i < 16; ++i) {
        auto *entry = saved_film_new_work_entry(entries, true);
        CHECK(entry == entries + i && entry->buffer_offset == i * 0x7f0000);
        entry->value = i * 300;
        entry->active = 1;
        entry->flags[2] = 0;
    }
    CHECK(saved_film_new_work_entry(entries, false) == 0);
    CHECK(saved_film_new_work_entry(entries, true) == 0);
    for (int i = 0; i < 16; ++i)
        CHECK(entries[i].active && entries[i].flags[0] && entries[i].value == i * 300);
    entries[3].flags[0] = entries[10].flags[0] = 0;
    CHECK(saved_film_new_work_entry(entries, false) == &entries[3]);
    CHECK(!entries[3].active && entries[3].flags[2] && entries[10].active);
    return true;
}

int main()
{
    constexpr int spans[] = { 432, 472, 480, 480, 472, 464, 536, 480, 496, 512, 560 };
    static_assert(NUMBEROF(spans) == k_game_engine_type_count);
    for (int engine = 0; engine < k_game_engine_type_count; ++engine)
        if (!check_rules(engine, spans[engine])) return 1;
    for (int engine = 0; engine < 16; ++engine)
        for (int prefix = 0; prefix < 64; ++prefix)
            if (!check_packet(engine, prefix)) return 1;
    if (!check_film() || !check_checkpoints()) return 1;
    printf("11 variant layouts, 10 saved modes, legacy PC, byte order, metadata edits, ID inputs, 2048 session envelopes and film spans passed\n");
    return 0;
}
#endif
