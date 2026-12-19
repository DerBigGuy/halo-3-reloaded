// Retry only admission refusals. An ambiguous network failure may already have stored the
// recording. Never retry it as a new match. No credentials or account identifiers in the slots.
// Ownership of the existing buffer moves to this queue for at most two retries on this sign-in.
typedef struct {
    u8 *data;
    u32 length, capacity, generation, permission;
    int category, seconds, attempts;
    u64 due;
} live_retry;
static live_retry telemetry_waiting[2]; // one summary and one compressed recording, <= 1.56 MB combined

static void telemetry_skip(int category, int reason, u32 length)
{
    PD_ADD(PM_RECORD_OMISSIONS, 1);
    PD_EVENT(PD_TRANSFER, category, -reason, 0, length);
}

// The heartbeat is the only reader of the two pending slots. The worker may also be executing
// synchronously on the calling thread, so reserve and take ownership under the existing lock.
static int telemetry_defer(live_retry job, int status)
{
    if ((status != 429 && status != 503) || job.attempts >= 2 ||
        job.permission != port_config_bot_telemetry_epoch() ||
        port_config_bot_telemetry() < job.category) return 0;
    ++job.attempts;
    job.due = lan_host_microseconds() + 70000000ull * (unsigned)job.attempts;
    live_retry *slot = &telemetry_waiting[job.category - 1];
    live_host_lock();
    int available = !slot->data && !g_live.stop_heartbeat && g_live.use_tls &&
        g_live.users[0].generation == job.generation;
    if (available) *slot = job;
    live_host_unlock();
    if (available) PD_EVENT(PD_TRANSFER, job.category, job.attempts, status, job.length);
    return available;
}

static void PORT_MS_ABI telemetry_retry_job(const void *data)
{
    const live_retry job = *(const live_retry *)data;
    live_account account;
    live_host_lock();
    const int current = g_live.use_tls && !g_live.stop_heartbeat &&
        g_live.users[0].generation == job.generation && snapshot_account_locked(0, &account);
    live_host_unlock();
    if (current && account.token[0] && job.permission == port_config_bot_telemetry_epoch() &&
        port_config_bot_telemetry() >= job.category) {
        char extra[64] = {0}, response[256];
        const int recording = job.category == 2;
        if (recording) {
            sbuf header;
            sb_init(&header, extra, sizeof(extra));
            sb_str(&header, "X-Bot-Duration: ");
            sb_i64(&header, job.seconds);
            sb_str(&header, "\r\n");
        }
        PD_ADD(PM_UPLOAD_RETRIED, 1);
        const int status = live_http_request_raw("POST",
            recording ? "/xlive/v1/bots/recordings" : "/xlive/v1/bots/telemetry", job.data, job.length,
            recording ? "application/octet-stream" : "application/json", recording ? "gzip" : 0,
            recording ? extra : 0, account.token, response, sizeof(response));
        diagnostic_delivery(job.category, status, job.length, job.attempts + 1);
        if (telemetry_defer(job, status)) return;
        if (status < 200 || status >= 300) telemetry_skip(job.category, 6, job.length);
    } else telemetry_skip(job.category, 5, job.length);
    lan_host_pages_free(job.data, job.capacity);
}

static void telemetry_retry_poll(u64 now)
{
    const u32 permission = port_config_bot_telemetry_epoch();
    for (int i = 0; i < 2; ++i) {
        live_retry *slot = &telemetry_waiting[i], pending = {0};
        live_host_lock();
        if (slot->data && (slot->due <= now || slot->permission != permission ||
                           g_live.users[0].generation != slot->generation)) {
            pending = *slot;
            slot->data = 0;
        }
        live_host_unlock();
        if (pending.data) port_live_post(telemetry_retry_job, &pending, sizeof(pending));
    }
}
