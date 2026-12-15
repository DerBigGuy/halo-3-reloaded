// clang -O2 -fms-extensions -Wl,-dead_strip live_population.c -o /tmp/live_population (macOS)
// Linux: use -ffunction-sections -fdata-sections -Wl,--gc-sections instead of -Wl,-dead_strip.
#include "../../sdk/online/live.c"
#include <assert.h>

static u64 now;
u64 lan_host_microseconds(void) { return now; }

int main(void)
{
    assert(port_live_halo3_population() == -1 && population_wanted);
    cache_population("{\"playersOnline\":77,\"playersOnlineByGame\":{\"odst\":73, \"halo3\": 4 }}");
    assert(port_live_halo3_population() == 4);
    now = 44000000;
    cache_population("{\"playersOnlineByGame\":{\"odst\":73},\"halo3\":77}");
    cache_population("{\"playersOnlineByGame\":{\"halo3\":-2}}");
    cache_population("{\"playersOnlineByGame\":{\"halo3\":1.5}}");
    cache_population("{\"playersOnlineByGame\":{\"halo3\":4294967300}}");
    cache_population("{\"playersOnlineByGame\":{\"halo3\":4}");
    assert(port_live_halo3_population() == 4);
    now = 45000000;
    assert(port_live_halo3_population() == -1);
    cache_population("{\"playersOnlineByGame\":{\"halo3\":0,\"odst\":3}}");
    assert(port_live_halo3_population() == 0);
    return 0;
}
