// The opt-in predicted campaign netcode: which games get it, and the script log the host sends. The exit code is the
// first failed line.
// clang++ -std=c++17 -fms-extensions -Wall -Wextra -Werror -Iinclude port/tools/tests/campaign_netcode.cpp
#include "networking/campaign_netcode_setting.h"
#include "networking/campaign_gameplay.h"
#include "networking/simulation_campaign_protocol.h"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

extern "C" int __cdecl port_config_campaign_predicted(void) { return 0; }

struct test_membership {
    struct peer {
        struct {
            struct {
                unsigned long bits;
                unsigned long get_unsafe() const { return bits; }
            } status_flags;
        } properties;
    } peers[4];
    // Sparse membership with the host in slot 1.
    long get_first_peer() const { return 1; }
    long get_next_peer(long index) const { return index == 1 ? 3 : -1; }
    long local_peer_index() const { return 1; }
    const peer *get_peer(long index) const { return &peers[index]; }
};

static int selection()
{
    test_membership lobby = {};
    unsigned long missing = campaign_missing_support(&lobby);
    CHECK(missing == 8);
    CHECK(campaign_wait_for_support(true, missing, 0));
    CHECK(campaign_wait_for_support(true, missing, 1499));
    CHECK(!campaign_wait_for_support(true, missing, 1500));
    CHECK(campaign_simulation_protocol(true, missing) == _network_game_simulation_protocol_synchronous);

    // A late remote update is enough even while the host's own status is still zero.
    lobby.peers[3].properties.status_flags.bits = k_campaign_predicted_peer_flags;
    missing = campaign_missing_support(&lobby);
    CHECK(missing == 0);
    CHECK(!campaign_wait_for_support(true, missing, 500));
    CHECK(campaign_simulation_protocol(true, missing) == _network_game_simulation_protocol_distributed);

    // Lockstep takes effect immediately even when every machine supports prediction.
    CHECK(campaign_simulation_protocol(false, missing) == _network_game_simulation_protocol_synchronous);
    test_membership fresh = {};
    CHECK(!campaign_wait_for_support(false, campaign_missing_support(&fresh), 0));
    CHECK(campaign_simulation_protocol(false, campaign_missing_support(&fresh)) == _network_game_simulation_protocol_synchronous);

    // Support fits the seventeen bits on the wire. No one flag, nor any pair, of an older build's says it.
    CHECK((k_campaign_predicted_peer_flags >> 17) == 0);
    for (int a = 0; a < 17; ++a)
        for (int b = 0; b < 17; ++b)
            CHECK(!campaign_peer_supports_predicted((1UL << a) | (1UL << b)));
    // Another version of it is not this one; the flags it does not use do not matter.
    for (unsigned long version = 0; version < 16; ++version)
        CHECK(campaign_peer_supports_predicted(k_campaign_predicted_signature | (version << k_campaign_predicted_version_shift)) ==
            (version == k_campaign_predicted_version));
    CHECK(campaign_peer_supports_predicted(k_campaign_predicted_peer_flags | 1 | (1 << 16)));
    return 0;
}

using namespace campaign_protocol;

static command make(unsigned short function, unsigned short count, int time)
{
    command entry = {};
    entry.function = function;
    entry.count = count;
    entry.time = time;
    for (int i = 0; i < count; ++i)
        entry.set(i, (e_argument_kind)(i % k_argument_kind_count), function * 100 - i);
    return entry;
}

static bool same(const command &a, const command &b)
{
    return a.function == b.function && a.count == b.count && a.time == b.time && a.kinds == b.kinds &&
        !memcmp(a.arguments, b.arguments, sizeof(a.arguments));
}

static int log_travels()
{
    static command_log<4096> host, client;
    const int total = 220;
    for (int i = 0; i < total; ++i)
        CHECK(host.append(make((unsigned short)(i * 7), (unsigned short)(i % (k_argument_count_max + 1)), i - 5)));

    // In batches of a message's size, and the smallest that always makes progress.
    const int limits[] = { 248, k_entry_words_max };
    for (int limit : limits) {
        client.clear();
        word batch[248];
        int batches = 0;
        while (const int taken = host.take(client.count, limit, batch)) {
            CHECK(taken <= limit);
            CHECK(client.receive(client.count, batch, taken));
            CHECK(!client.receive(client.count - taken, batch, taken)); // the same batch twice
            ++batches;
        }
        CHECK(batches > 1 && client.count == host.count);
        int cursor = 0;
        for (int i = 0; i < total; ++i) {
            command got;
            const int size = decode_command(client.words + cursor, client.count - cursor, got);
            CHECK(size && same(got, make((unsigned short)(i * 7), (unsigned short)(i % (k_argument_count_max + 1)), i - 5)));
            cursor += size;
        }
        CHECK(cursor == client.count);
    }
    word batch[8];
    CHECK(host.take(-1, 8, batch) == 0 && host.take(host.count, 8, batch) == 0 && host.take(host.count + 4, 8, batch) == 0);
    return 0;
}

static int refuses_bad_input()
{
    static command_log<64> log;
    word words[k_entry_words_max + 4] = {};
    const command entry = make(12, 4, 900);
    const int size = encode_command(entry, words);
    command got;
    CHECK(size == k_header_words + 4 && decode_command(words, size, got) == size && same(got, entry));
    for (int short_by = 1; short_by <= size; ++short_by)
        CHECK(!decode_command(words, size - short_by, got));
    CHECK(!log.receive(0, words, size - 1) && log.count == 0);
    CHECK(!log.receive(1, words, size) && !log.receive(-1, words, size) && !log.receive(0, words, -1) && log.count == 0);

    words[0] = 12 | (k_argument_count_max + 1) << 16; // too many arguments
    CHECK(!decode_command(words, k_entry_words_max + 4, got));
    encode_command(entry, words);
    words[2] |= 7; // a kind there is none of
    CHECK(!decode_command(words, size, got));
    encode_command(entry, words);
    words[2] |= 1u << (5 * k_kind_bits); // a kind for an argument it does not have
    CHECK(!decode_command(words, size, got));

    // A full log takes nothing more, and keeps what it has.
    int appended = 0;
    while (log.append(entry))
        ++appended;
    CHECK(appended == 64 / size && log.count == appended * size);
    encode_command(entry, words);
    CHECK(!log.receive(log.count, words, size) && log.count == appended * size);
    return 0;
}

static int goes_back_to_a_checkpoint()
{
    static command_log<256> host, client;
    int at_checkpoint = 0;
    for (int time = 0; time < 20; ++time) {
        CHECK(host.append(make((unsigned short)time, 3, time / 2 * 10))); // two commands a tick
        if (time == 11)
            at_checkpoint = host.count;
    }
    const int all = host.count;
    host.truncate_after(90);
    CHECK(host.count == all); // nothing is later
    host.truncate_after(50);  // what its own tick did is in the checkpoint
    CHECK(host.count == at_checkpoint);
    CHECK(host.append(make(77, 1, 60)) && host.take(0, 256, client.words) == host.count);
    host.truncate_after(-1);
    CHECK(host.count == 0);
    host.truncate_after(5);
    CHECK(host.count == 0);

    // Only objects are renamed, whatever else has the same value.
    static command_log<64> log;
    command entry = {};
    entry.function = 5;
    entry.count = 4;
    entry.set(0, _argument_entity, 9);
    entry.set(1, _argument_plain, 9);
    entry.set(2, _argument_name, 9);
    entry.set(3, _argument_entity, 10);
    CHECK(log.append(make(6, 0, 1)) && log.append(entry) && log.append(entry));
    translate_entities(log.words, log.count, [](int value) { return value == 9 ? -1 : value + 100; });
    int cursor = k_header_words;
    for (int i = 0; i < 2; ++i) {
        command got;
        cursor += decode_command(log.words + cursor, log.count - cursor, got);
        CHECK(got.arguments[0] == -1 && got.arguments[1] == 9 && got.arguments[2] == 9 && got.arguments[3] == 110);
        CHECK(got.kinds == entry.kinds);
    }
    CHECK(cursor == log.count);
    return 0;
}

static int catching_up()
{
    CHECK(!command_is_history(100, 100, 180) && !command_is_history(100, 280, 180) && command_is_history(100, 281, 180));
    CHECK(!command_is_history(300, 100, 180)); // newer than the newest heard of
    CHECK(name_hash("arbiter") != name_hash("arbite") && name_hash("chief") == name_hash("chief") && name_hash("a"));
    return 0;
}

static int gameplay()
{
    using namespace campaign_gameplay;
    CHECK(lockstep_campaign(1, 2) && lockstep_campaign(1, 3));
    CHECK(!lockstep_campaign(1, 1) && !lockstep_campaign(1, 5) && !lockstep_campaign(2, 3));
    CHECK(nearby_in_loaded_section(4, 2, 2, 16.0f));
    CHECK(!nearby_in_loaded_section(4, 2, 2, 16.1f));
    CHECK(!nearby_in_loaded_section(4, 2, 3, 1.0f));
    CHECK(!nearby_in_loaded_section(0, 2, 2, 1.0f));
    CHECK(!nearby_in_loaded_section(~0ul, 255, 255, 1.0f));
    CHECK(rack_matches(42, 42, -1, 7) && rack_matches(-1, 42, -1, -1));
    CHECK(!rack_matches(41, 42, -1, 7) && !rack_matches(-1, 42, -1, 7));
    CHECK(!rack_matches(-1, -1, -1, -1) && !rack_matches(42, 42, 1, 7));
    struct Actor { bool used; bool exists() const { return used; } } actors[16] = {};
    for (long i = 0; i < 16; ++i) {
        CHECK(free_actor_slot(actors) == i);
        actors[i].used = true;
    }
    CHECK(free_actor_slot(actors) == -1);
    actors[11].used = false;
    CHECK(free_actor_slot(actors) == 11);
    return 0;
}

static int enemy_poses()
{
    using namespace campaign_gameplay;
    CHECK(axis(1.0f) == 127 && axis(-1.0f) == -127 && axis(0.0f) == 0);
    CHECK(axis(2.0f) == 0 && axis(-1.5f) == 0 && axis(0.0f / 0.0f) == 0); // never -128: the client skips that
    CHECK(pose_period(25, false, false, false) == 6 && pose_period(25, false, false, true) == 3);
    CHECK(pose_period(300, true, false, false) == 6 && pose_period(300, false, false, false) == 12);
    CHECK(pose_period(800, false, true, false) == 6 && pose_period(800, false, true, true) == 3);
    CHECK(pose_period(800, false, false, false) == 12 && pose_period(1700, true, true, true) == 30);
    recent_queue<int, 3> queue = {};
    queue.push(1); queue.push(2); queue.push(3);
    CHECK(queue.count == 3 && queue.front() == 1);
    queue.push(4); // full: the oldest goes
    CHECK(queue.count == 3 && queue.front() == 2);
    queue.pop(); queue.pop();
    CHECK(queue.count == 1 && queue.front() == 4);
    queue.pop();
    CHECK(queue.count == 0);
    return 0;
}

int main()
{
    int (*const tests[])() = { gameplay, enemy_poses, selection, log_travels, refuses_bad_input, goes_back_to_a_checkpoint, catching_up };
    for (auto test : tests)
        if (const int line = test())
            return line & 255 ? line : 255;
    return 0;
}
