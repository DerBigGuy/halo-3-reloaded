// Include the same bounded queue as the Live worker. Use its expected contracts with fake
// transport, clock, permission changes and sign-in changes. No network or background work.
#define main recorder_main
#include "diagnostics.c"
#undef main

typedef unsigned char u8;
typedef unsigned u32;
typedef unsigned long long u64;
typedef struct { char token[2]; } live_account;
typedef struct { char *s; unsigned len; } sbuf;
static void sb_init(sbuf *s, char *p, unsigned cap) { assert(cap >= 64); s->s=p; s->len=0; p[0]=0; }
static void sb_str(sbuf *s, const char *v) { strcpy(s->s+s->len, v); s->len += (unsigned)strlen(v); }
static void sb_i64(sbuf *s, int seconds) { assert(seconds == 120); sb_str(s, "120"); }

static struct { int use_tls, stop_heartbeat; struct { unsigned generation; } users[1]; } g_live;
static unsigned permission = 1;
static int level = 2;
static int lock, calls, status, frees, deliveries;
static int PORT_MS_ABI port_config_bot_telemetry(void) { return level; }
static unsigned PORT_MS_ABI port_config_bot_telemetry_epoch(void) { return permission; }
static void live_host_lock(void) { assert(!lock); ++lock; }
static void live_host_unlock(void) { assert(lock == 1); --lock; }
static int snapshot_account_locked(int i, live_account *account)
{
    assert(i == 0 && lock); strcpy(account->token, "t"); return 1;
}
static int live_http_request_raw(const char *method, const char *path, const u8 *bytes, u32 n,
    const char *mime, const char *encoding, const char *extra, const char *token, char *response, unsigned capacity)
{
    assert(!lock && !strcmp(method, "POST") && !strcmp(token, "t") && response && capacity);
    assert(n == 6 && bytes[0] == 16);
    if (encoding) {
        assert(!strcmp(path, "/xlive/v1/bots/recordings") && !strcmp(encoding, "gzip"));
        assert(!strcmp(mime, "application/octet-stream") && !strcmp(extra, "X-Bot-Duration: 120\r\n"));
    } else {
        assert(!strcmp(path, "/xlive/v1/bots/telemetry") && !strcmp(mime, "application/json") && !extra);
    }
    ++calls;
    return status;
}
static void diagnostic_delivery(int category, int code, unsigned n, unsigned attempt)
{
    assert(attempt == (deliveries == 2 || deliveries == 3 ? 3u : 2u));
    assert(n == 6 && (category == 1 || category == 2) && status == code);
    ++deliveries;
}
static void lan_host_pages_free(void *p, unsigned size) { assert(p && size == 8); ++frees; free(p); }
static void port_live_post(void (PORT_MS_ABI *fn)(const void *), const void *value, unsigned size)
{
    assert(!lock && size); fn(value);
}

#include "../../sdk/online/telemetry_retry.inl"

static live_retry sample(int category)
{
    live_retry job = {(u8 *)calloc(1, 8), 6, 8, g_live.users[0].generation, permission, category, 120, 0, 0};
    assert(job.data); job.data[0] = 16;
    return job;
}
int main(void)
{
    g_live.use_tls = 1;
    g_live.users[0].generation = 4;
    live_retry temporary = sample(1);
    assert(!telemetry_defer(temporary, 400) && !telemetry_defer(temporary, 0));
    assert(telemetry_defer(temporary, 503) && !telemetry_defer(temporary, 429));
    assert(telemetry_defer(sample(2), 429));
    telemetry_retry_poll(clock_us);
    assert(!calls && !frees);
    clock_us += 70000000;
    status = 503;
    telemetry_retry_poll(clock_us);
    assert(calls == 2 && !frees);
    clock_us += 140000000;
    telemetry_retry_poll(clock_us);
    assert(calls == 4 && frees == 2);
    assert(telemetry_defer(sample(1), 503));
    ++permission; // revoke and re-enable before a queued upload
    telemetry_retry_poll(clock_us);
    assert(calls == 4 && frees == 3);
    assert(telemetry_defer(sample(2), 429));
    ++g_live.users[0].generation;
    telemetry_retry_poll(clock_us);
    assert(calls == 4 && frees == 4);
    assert(telemetry_defer(sample(2), 429));
    level = 1;
    clock_us += 70000000;
    telemetry_retry_poll(clock_us);
    assert(calls == 4 && frees == 5);
    assert(telemetry_defer(sample(1), 503));
    status = 200;
    clock_us += 70000000;
    telemetry_retry_poll(clock_us);
    assert(calls == 5 && frees == 6 && deliveries == 5);
    return 0;
}
