#ifndef NETWORKING_SIMULATION_CAMPAIGN_PROTOCOL_H
#define NETWORKING_SIMULATION_CAMPAIGN_PROTOCOL_H

#include <string.h>

// PC only: what the host of a predicted campaign game sends its clients (simulation_campaign_state.cpp): the commands
// its scripts gave, in order. The log is a run of 32-bit words addressed from the start of the mission, so a machine
// says which word it has next, and one that starts over reads it again from the first. No game types here: the unit
// test (port/tools/tests/campaign_netcode.cpp) builds with the host's compiler.
namespace campaign_protocol {

typedef unsigned int word;

enum { k_header_words = 3, k_argument_count_max = 10, k_entry_words_max = k_header_words + k_argument_count_max };

// What an argument's word holds.
enum e_argument_kind
{
    _argument_plain,     // the value: a number, or an index into the map both machines loaded
    _argument_entity,    // an object, by its replicated entity (in the host's own log, by its gamestate entity)
    _argument_name,      // an object only this machine has, by its scenario name
    _argument_cinematic, // a cutscene's object, by the hash of its name
    _argument_string,    // an offset into the scenario's script strings
    k_argument_kind_count
};
enum { k_kind_bits = 3 };
static_assert(k_argument_count_max * k_kind_bits <= 32, "the kinds share one word");

struct command
{
    unsigned short function;
    unsigned short count;
    int time;                              // the host's game time
    word kinds;
    int arguments[k_argument_count_max];

    e_argument_kind kind(int index) const { return (e_argument_kind)((kinds >> (index * k_kind_bits)) & 7); }
    void set(int index, e_argument_kind argument_kind, int value)
    {
        kinds |= (word)argument_kind << (index * k_kind_bits);
        arguments[index] = value;
    }
};

// The words a command at `words` takes; 0 when `available` does not hold all of it or it is malformed.
inline int command_words(const word *words, int available)
{
    if (available < k_header_words)
        return 0;
    const int count = (int)(words[0] >> 16);
    return count <= k_argument_count_max && k_header_words + count <= available ? k_header_words + count : 0;
}

inline int encode_command(const command &from, word *to)
{
    to[0] = from.function | ((word)from.count << 16);
    to[1] = (word)from.time;
    to[2] = from.kinds;
    for (int i = 0; i < from.count; ++i)
        to[k_header_words + i] = (word)from.arguments[i];
    return k_header_words + from.count;
}

inline int decode_command(const word *from, int available, command &to)
{
    const int size = command_words(from, available);
    if (!size)
        return 0;
    memset(&to, 0, sizeof(to));
    to.function = (unsigned short)from[0];
    to.count = (unsigned short)(from[0] >> 16);
    to.time = (int)from[1];
    to.kinds = from[2];
    for (int i = 0; i < k_argument_count_max; ++i) {
        if (i < to.count ? to.kind(i) >= k_argument_kind_count : to.kind(i) != _argument_plain)
            return 0;
        if (i < to.count)
            to.arguments[i] = (int)from[k_header_words + i];
    }
    return to.kinds >> (k_argument_count_max * k_kind_bits) ? 0 : size;
}

template<int t_capacity>
struct command_log
{
    int count;                             // words in it
    word words[t_capacity];

    void clear() { count = 0; }
    // The host went back to `time`: what its scripts did after that has not happened.
    void truncate_after(int time)
    {
        for (int used = 0; used < count;) {
            const int size = command_words(words + used, count - used);
            if (!size || (int)words[used + 1] > time) {
                count = used;
                return;
            }
            used += size;
        }
    }
    bool append(const command &entry)
    {
        if (count + k_header_words + entry.count > t_capacity)
            return false;
        count += encode_command(entry, words + count);
        return true;
    }
    // Whole commands from `cursor` that fit in `limit` words.
    int take(int cursor, int limit, word *to) const
    {
        int taken = 0;
        while (cursor >= 0 && cursor + taken < count) {
            const int size = command_words(words + cursor + taken, count - cursor - taken);
            if (!size || taken + size > limit)
                break;
            taken += size;
        }
        if (taken)
            memcpy(to, words + cursor, taken * sizeof(word));
        return taken;
    }
    // A batch that starts at word `start`: only what follows on from what is here, and only whole commands.
    bool receive(int start, const word *from, int size)
    {
        if (start != count || size < 0 || count + size > t_capacity)
            return false;
        command entry;
        for (int used = 0; used < size;) {
            const int step = decode_command(from + used, size - used, entry);
            if (!step)
                return false;
            used += step;
        }
        memcpy(words + count, from, size * sizeof(word));
        count += size;
        return true;
    }
};

// Gives every object argument in a run of whole commands the name translate(value) has for it.
template<typename t_translate>
inline void translate_entities(word *words, int count, t_translate translate)
{
    for (int used = 0; used < count;) {
        const int size = command_words(words + used, count - used);
        if (!size)
            return;
        for (int i = 0; i < size - k_header_words; ++i)
            if (((words[used + 2] >> (i * k_kind_bits)) & 7) == _argument_entity)
                words[used + k_header_words + i] = (word)translate((int)words[used + k_header_words + i]);
        used += size;
    }
}

// A cutscene object's name (as its table spells it) in one word.
inline int name_hash(const char *name)
{
    word hash = 2166136261u;
    for (; *name; ++name)
        hash = (hash ^ (unsigned char)*name) * 16777619u;
    return (int)hash;
}

// A command this far behind the newest one the host sent is history: a machine catching up sets the state it leaves
// but does not play its sounds, effects and titles over the mission.
inline bool command_is_history(int time, int newest, int ticks)
{
    return newest - time > ticks;
}

} // namespace campaign_protocol

#endif // NETWORKING_SIMULATION_CAMPAIGN_PROTOCOL_H
