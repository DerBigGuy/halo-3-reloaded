// clang++ -fms-extensions matchmaking_population.cpp -o /tmp/matchmaking_population
#include "../../../include/interface/matchmaking_population.h"
#include <cassert>

int main()
{
    struct Entry { long hopper_id, hopper_population; };
    Entry entries[32] = {{108,19}, {109,3}, {106,2}, {125,2}, {127,2}, {114,1}};
    assert(matchmaking_sample_population(32, entries));
    assert(!matchmaking_sample_population(31, entries));
    entries[31].hopper_id = 110;
    assert(!matchmaking_sample_population(32, entries));
    entries[31].hopper_id = 0;
    entries[0].hopper_population = 18;
    assert(!matchmaking_sample_population(32, entries));
}
