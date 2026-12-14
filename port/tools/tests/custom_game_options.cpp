// CPU-only. clang++ -std=c++17 -Iinclude port/tools/tests/custom_game_options.cpp -o custom_game_options
#include <cstdio>
#include <cwchar>
#include "game/custom_game_presets.h"
#include "interface/custom_game_bots.h"

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

struct rule_check
{
    unsigned long long hash = 14695981039346656037ull;
    unsigned bits = 0;
    bool valid = true;

    void write_integer(const char *, unsigned value, int width)
    {
        if (width <= 0 || width > 16 || value >= 1u << width)
        {
            valid = false;
            return;
        }
        for (int i = width - 1; i >= 0; --i)
            hash = (hash ^ ((value >> i) & 1)) * 1099511628211ull;
        bits += width;
    }
    void write_bool(const char *name, bool value) { write_integer(name, value, 1); }
};

int main(int argc, char **)
{
    using namespace custom_presets;
    CHECK(custom_game_bots::count == 16);
    for (int i = -1; i < 217; ++i)
        CHECK(custom_game_bots::root(i) == ((159 <= i && i <= 162) || (164 <= i && i <= 168)));
    CHECK(!find(_game_engine_slayer, first_id - 1));
    CHECK(!find(_game_engine_slayer, first_id + count));
    unsigned per_engine[k_game_engine_type_count] = {};
    rule_check checks[count];
    for (long i = 0; i < count; ++i)
    {
        const preset &p = presets[i];
        CHECK(p.engine > _game_engine_none && p.engine < k_game_engine_type_count && p.engine != _game_engine_sandbox);
        CHECK(find(p.engine, first_id + i) == &p);
        CHECK(!find(_game_engine_sandbox, first_id + i));
        CHECK(p.name[0] && std::wcslen(p.name) < 16);
        CHECK(p.description[0] && std::wcslen(p.description) < 128);
        CHECK(++per_engine[p.engine] < 151);
        for (auto traits : p.common)
            CHECK(traits);
        for (int j = 0; j < 4; ++j)
            CHECK((p.special[j] != nullptr) == (j < layouts[p.engine].trait_count));
        write_rules(checks[i], p);
        CHECK(checks[i].valid && checks[i].bits <= 1024);
        for (long j = 0; j < i; ++j)
        {
            if (presets[j].engine != p.engine)
                continue;
            CHECK(std::wcscmp(presets[j].name, p.name) != 0);
            CHECK(checks[j].hash != checks[i].hash);
        }
        if (argc > 1)
            std::printf("%d %u %016llx %ls\n", (int)p.engine, checks[i].bits, checks[i].hash, p.name);
    }
    for (int i = 1; i < k_game_engine_type_count; ++i)
        CHECK((per_engine[i] > 0) == (i != _game_engine_sandbox));
    return 0;
}
