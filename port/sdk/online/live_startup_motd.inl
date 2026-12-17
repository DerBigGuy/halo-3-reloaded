// Included once by live.c. Only the first real player's registration asks for artwork. A split-screen sign-in
// or a reconnect must not replace a message the UI is reading, or bring up another one later in the game.
enum { MOTD_WAITING, MOTD_FETCHING, MOTD_READY, MOTD_SHOWN, MOTD_FINISHED };
#define MOTD_RESPONSE_CAP (88u * 1024u)
static int g_motd_state;
static port_startup_motd g_motd;
static u64 g_motd_expires_us;
static char g_motd_broadcast_id[64];

static int motd_begin(void)
{
    int expected = MOTD_WAITING;
    return __atomic_compare_exchange_n(&g_motd_state, &expected, MOTD_FETCHING, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

void port_live_cancel_startup_motd(void)
{
    __atomic_store_n(&g_motd_state, MOTD_FINISHED, __ATOMIC_RELEASE);
}

void port_live_startup_motd_shown(void)
{
    // Pin the snapshot through dismissal. The matching notification ID stays suppressed across reconnects.
    __atomic_store_n(&g_motd_state, MOTD_SHOWN, __ATOMIC_RELEASE);
}

PORT_MS_ABI const port_startup_motd *port_live_startup_motd(void)
{
    const int state = __atomic_load_n(&g_motd_state, __ATOMIC_ACQUIRE);
    if (state == MOTD_SHOWN)
        return &g_motd;
    if (state != MOTD_READY)
        return 0;
    if (g_motd_expires_us && lan_host_microseconds() >= g_motd_expires_us)
        return 0;
    return &g_motd;
}

// A bounded base64 string in the worker's private, mutable response. Temporarily terminate at the closing
// quote so base64_decode never consumes the next field, even when the encoding has no trailing '='.
static u32 motd_bytes(char *value, u8 *out, u32 capacity)
{
    if (!value || *value != '"')
        return 0;
    char *start = value + 1, *end = start;
    const u32 limit = ((capacity + 2u) / 3u) * 4u;
    while ((u32)(end - start) < limit && b64_val(*end) >= 0)
        end++;
    u32 padding = 0;
    while (padding < 2 && *end == '=') {
        padding++;
        end++;
    }
    const u32 n = (u32)(end - start);
    if (!n || n > limit || (n & 3) != 0 || *end != '"' || n / 4 * 3 - padding > capacity)
        return 0;
    *end = 0;
    const u32 size = base64_decode(start, out, capacity);
    *end = '"';
    return size;
}

static int motd_read(char *response, u64 xuid)
{
    const char *obj = json_find_key(response, "startupMotd");
    if (!obj || *obj != '{' || !account_json_string(obj, "title", g_motd.title, sizeof(g_motd.title)) || !g_motd.title[0])
        return 0;
    const u32 length = motd_bytes((char *)json_find_key(obj, "body64"), (u8 *)g_motd.body, sizeof(g_motd.body) - 1);
    if (!length)
        return 0;
    for (u32 i = 0; i < length; i++)
        if ((u8)g_motd.body[i] < 0x20 && g_motd.body[i] != '\n')
            return 0;
    g_motd.body[length] = 0;
    g_motd.xuid = xuid;
    g_motd.jpeg_size = motd_bytes((char *)json_find_key(obj, "image"), g_motd.jpeg, sizeof(g_motd.jpeg));
    account_json_string(obj, "broadcastId", g_motd_broadcast_id, sizeof(g_motd_broadcast_id));
    const char *lifetime = json_find_key(obj, "validForMs");
    if (lifetime) {
        u32 ms;
        if (!json_read_uint(lifetime, &ms) || !ms)
            return 0;
        g_motd_expires_us = lan_host_microseconds() + (u64)ms * 1000;
    }
    return 1;
}

static void motd_finish(char *response, u64 xuid, int registered)
{
    // Release the slot for a failed registration's retry, but never reopen a startup window the menu closed.
    int expected = MOTD_FETCHING;
    const int next = !registered ? MOTD_WAITING : motd_read(response, xuid) ? MOTD_READY : MOTD_FINISHED;
    __atomic_compare_exchange_n(&g_motd_state, &expected, next, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}

static int motd_covers_notice(const char *id)
{
    return port_live_startup_motd() && str_len(id) == str_len(g_motd_broadcast_id) &&
        __builtin_memcmp(id, g_motd_broadcast_id, str_len(id)) == 0;
}
