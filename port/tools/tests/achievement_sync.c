#include "../../sdk/online/live.c"
#include <assert.h>

int main(void)
{
    assert(selected_player_matches("Sk0rge", "sk0rge", "SK0RGE"));
    assert(!selected_player_matches("Sk0rge", "Sk0rge", "Skorge"));
    assert(!selected_player_matches("Sk0rge", "Skorge", "Sk0rge"));
    assert(selected_player_matches(0, "Local", "Online"));

    live_achievements_job job = { 0 };
    job.user_index = 1;
    job.generation = 3;
    job.sequence = 5;
    job.count = 1;
    job.ids[0] = 7;
    g_live.users[1].signed_in = 1;
    g_live.users[1].generation = job.generation;
    achievement_retries[1].sequence = job.sequence;
    assert(!schedule_achievement_retry(&job, 401, 1));
    assert(!schedule_achievement_retry(&job, 404, 1));
    assert(schedule_achievement_retry(&job, 503, 1));
    assert(achievement_retries[1].due == 30000001ull);
    job = achievement_retries[1].job;
    assert(job.attempt == 1 && job.ids[0] == 7);
    assert(schedule_achievement_retry(&job, 429, 2));
    assert(achievement_retries[1].due == 120000002ull);
    assert(!schedule_achievement_retry(&achievement_retries[1].job, 0, 3));
    assert(achievement_retryable(-1, 0) && achievement_retryable(408, 0));
    g_live.users[1].signed_in = 0;
    assert(!achievement_current(&job));
    g_live.users[1].signed_in = 1;
    g_live.users[1].generation++;
    assert(!schedule_achievement_retry(&job, 500, 4));
    job.generation++;
    achievement_retries[1].sequence++;
    assert(!achievement_current(&job));
    return 0;
}
