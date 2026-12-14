// Included by live.c. Control goes through the Live worker. Voice uses
// one separate thread while joined so it never blocks lobby or game calls.
#include "live_social.h"
#include "../xhv/xhv_voice.h"

static struct {
    live_social_view view;
    char key[25];
    u32 generation, revision, channel_epoch;
    int running, leaving, mic_muted;
    u64 local_profile;
    unsigned local_channel;
} g_social;

static void social_stop_locked(int unexpected)
{
    // A kick or server restart must never broadcast an ongoing private
    // conversation to the match. Only an explicit action reopens the mic.
    const unsigned mode = unexpected && g_social.view.channel != XHV_GAME_CHAT ? XHV_GAME_LISTEN_ONLY : XHV_GAME_CHAT;
    g_social.key[0] = 0;
    g_social.view.connected = 0;
    g_social.view.channel = mode;
    g_social.mic_muted = 0;
    ++g_social.channel_epoch;
    xhv_party_channel(mode);
}

static void social_logout_locked(void)
{
    social_stop_locked(0);
    g_social.local_profile = 0;
    g_social.leaving = 0;
    ++g_social.revision;
    __builtin_memset(&g_social.view, 0, sizeof(g_social.view));
}

void live_social_snapshot(live_social_view *view)
{
    port_profile_user_info profile;
    port_profile_user(0, &profile);
    live_host_lock();
    const live_user *u = &g_live.users[0];
    if (u->signed_in && u->generation == g_social.generation && u->xuid == g_social.view.owner)
        *view = g_social.view;
    else
        __builtin_memset(view, 0, sizeof(*view));
    if (profile.kind == PORT_SIGNIN_PROFILE && !view->members) {
        if (!view->owner) view->owner = profile.xuid;
        if (g_social.local_profile && g_social.local_profile == profile.xuid) {
            view->local = view->members = 1;
            view->channel = g_social.local_channel;
            view->member[0].xuid = view->leader = view->owner;
            sbuf name;
            sb_init(&name, view->member[0].gamertag, sizeof(view->member[0].gamertag));
            sb_str(&name, profile.name);
        }
    }
    live_host_unlock();
}

static const char *social_list(const char *obj, const char *key)
{
    const char *p = json_find_key(obj, key);
    return p && *skip_ws(p) == '[' ? skip_ws(skip_ws(p) + 1) : "";
}

static const char *social_next(const char *item)
{
    const char *next = skip_ws(json_skip_value(item));
    return next > item && *next == ',' ? skip_ws(next + 1) : "";
}

static u64 social_xuid(const char *item, const char *key)
{
    char text[17] = {0};
    u64 id = 0;
    return account_json_string(item, key, text, sizeof(text)) && str_len(text) == 16 && parse_hex_u64(text, &id) ? id
                                                                                                                 : 0;
}

static unsigned social_letters(const char *obj, const char *key, live_letter *rows, unsigned limit, int mail)
{
    unsigned n = 0;
    for (const char *p = social_list(obj, key); *p == '{' && n < limit; p = social_next(p)) {
        live_letter row = {0};
        row.xuid = social_xuid(p, "xuid");
        if (!row.xuid || !account_json_string(p, "gamertag", row.gamertag, sizeof(row.gamertag)))
            continue;
        if (mail && (!account_json_string(p, "id", row.id, sizeof(row.id)) || str_len(row.id) != 24))
            continue;
        if (mail == 2) {
            if (!account_json_string(p, "text", row.text, sizeof(row.text)))
                continue;
            const char *read = json_find_key(p, "unread");
            if (read)
                json_read_uint(read, &row.unread);
        }
        rows[n++] = row;
    }
    return n;
}

static void social_voice_thread(void *unused)
{
    (void)unused;
    char reply[24000];
    for (;;) {
        char token[LIVE_TOKEN_CAPACITY], key[25];
        live_host_lock();
        const live_user *u = &g_live.users[0];
        if (!g_social.key[0] || !u->signed_in || u->generation != g_social.generation ||
            u->xuid != g_social.view.owner) {
            if (g_social.key[0])
                social_stop_locked(0);
            g_social.running = 0;
            live_host_unlock();
            return;
        }
        __builtin_memcpy(token, u->token, sizeof(token));
        __builtin_memcpy(key, g_social.key, sizeof(key));
        unsigned channel = g_social.view.channel, epoch = g_social.channel_epoch;
        unsigned char audio[240];
        unsigned n = xhv_party_read(audio, sizeof(audio));
        live_host_unlock();

        char body[640];
        sbuf out;
        sb_init(&out, body, sizeof(body));
        sb_str(&out, "{\"key\":");
        sb_json_str(&out, key);
        sb_str(&out, channel ? ",\"listen\":true" : ",\"listen\":false");
        sb_str(&out, ",\"audio\":\"");
        if (channel == XHV_PARTY_CHAT)
            sb_hex_bytes(&out, audio, n);
        sb_str(&out, "\"}");
        u64 start = lan_host_microseconds();
        int status = live_http_request_auth("POST", "/xlive/v1/social/voice", body, token, reply, sizeof(reply));
        live_host_lock();
        int lost = 0;
        if (epoch == g_social.channel_epoch && g_social.key[0] && u->signed_in &&
            u->generation == g_social.generation && u->xuid == g_social.view.owner) {
            if (status == 403 || status == 401 || status == 404) {
                social_stop_locked(!g_social.leaving);
                lost = g_social.view.channel == XHV_GAME_LISTEN_ONLY ? 2 : 1;
            } else if (status == 200 && channel) {
                for (const char *p = social_list(reply, "packets"); *p == '{'; p = social_next(p)) {
                    u64 from = social_xuid(p, "from");
                    char hex[481];
                    if (!from || !account_json_string(p, "data", hex, sizeof(hex)))
                        continue;
                    unsigned size = str_len(hex);
                    if (size % 40 || !parse_hex_bytes(hex, audio, size / 2))
                        continue;
                    for (unsigned i = 0; i < g_social.view.members; ++i) {
                        const live_letter *peer = &g_social.view.member[i];
                        if (peer->xuid == from && !peer->muted)
                            xhv_party_receive(i, from, audio, size / 2);
                    }
                }
            }
        }
        live_host_unlock();
        if (lost) {
            guide_social_updated();
            guide_toast_post(GUIDE_TOAST_FRIEND, "Party ended", lost == 2 ? "Game mic paused" : "Returned to game chat",
                             "", "Guide > Party");
        }
        unsigned delay = !channel ? 600 : status == 200 ? 65 : 750;
        unsigned elapsed = (unsigned)((lan_host_microseconds() - start) / 1000);
        if (elapsed < delay)
            live_host_sleep_ms(delay - elapsed);
    }
}

static int social_current(u64 owner, u32 gen)
{
    const live_user *u = &g_live.users[0];
    return u->signed_in && owner == u->xuid && gen == u->generation;
}

// Ignore a heartbeat that was started before a more recent action.
static void social_update(const char *reply, u64 owner, u32 gen, u32 revision)
{
    const char *obj = json_find_key(reply, "social");
    if (!obj || *skip_ws(obj) != '{')
        return;
    live_social_view v = {0};
    char key[25] = {0};
    v.owner = owner;
    v.supported = 1;
    v.leader = social_xuid(obj, "leader");
    account_json_string(obj, "party", v.party, sizeof(v.party));
    account_json_string(reply, "key", key, sizeof(key));
    v.members = social_letters(obj, "members", v.member, 8, 0);
    v.offers = social_letters(obj, "offers", v.offer, 8, 1);
    v.messages = social_letters(obj, "messages", v.message, 32, 2);
    live_host_lock();
    if (!social_current(owner, gen) || (revision && revision != g_social.revision + 1)) {
        live_host_unlock();
        return;
    }
    const live_social_view *old = &g_social.view;
    int offer = v.offers && (!old->offers || !same_text_ci(old->offer[0].id, v.offer[0].id));
    int message =
        v.messages && v.message[0].unread && (!old->messages || !same_text_ci(old->message[0].id, v.message[0].id));
    int ended = old->connected && !same_text_ci(old->party, v.party);
    const int changed_party = old->owner != owner || gen != g_social.generation || !same_text_ci(old->party, v.party);
    if (changed_party && !(g_social.local_profile && !v.members))
        social_stop_locked(old->owner == owner && gen == g_social.generation && !g_social.leaving);
    else {
        for (unsigned i = 0; i < v.members; i++)
            for (unsigned j = 0; j < old->members; j++)
                if (old->member[j].xuid == v.member[i].xuid)
                    v.member[i].muted = old->member[j].muted;
    }
    v.channel = old->channel;
    g_social.view = v;
    g_social.generation = gen;
    ++g_social.revision;
    // A capability poll can finish after the user started a local party.
    // Keep it private until they explicitly connect it to the service.
    if (v.members) g_social.local_profile = 0;
    int failed = 0;
    if (v.members && str_len(key) == 24) {
        __builtin_memcpy(g_social.key, key, sizeof(key));
        g_social.view.channel = XHV_PARTY_CHAT;
        ++g_social.channel_epoch;
        xhv_party_channel(XHV_PARTY_CHAT);
        if (!g_social.running) {
            g_social.running = live_host_thread_start(social_voice_thread, 0) == 0;
            if (!g_social.running) {
                social_stop_locked(1);
                failed = 1;
            }
        }
    }
    g_social.view.connected = g_social.key[0] != 0;
    live_host_unlock();
    guide_social_updated();
    if (message)
        guide_toast_post(GUIDE_TOAST_FRIEND, "New Message", v.message[0].gamertag, "", "Guide > Messages");
    if (offer)
        guide_toast_post(GUIDE_TOAST_FRIEND, "Party Invite", v.offer[0].gamertag, "", "Guide > Party");
    if (ended && !key[0])
        guide_toast_post(GUIDE_TOAST_FRIEND, "Left Party",
                         v.channel == XHV_GAME_LISTEN_ONLY ? "Game mic paused" : "Returned to game chat", "",
                         "Guide > Party");
    if (failed)
        guide_toast_post(GUIDE_TOAST_FRIEND, "Party Chat", "Voice could not start", "", "");
}

static int social_secure(void)
{
    return g_live.use_tls || same_text_ci(g_live.server_host, "127.0.0.1") ||
           same_text_ci(g_live.server_host, "localhost");
}

typedef struct {
    u64 owner, target;
    u32 generation;
    char action[16], id[25], text[161];
} social_job;

static PORT_MS_ABI void social_job_run(const void *data)
{
    social_job job;
    __builtin_memcpy(&job, data, sizeof(job));
    char token[LIVE_TOKEN_CAPACITY];
    live_host_lock();
    int valid = social_current(job.owner, job.generation);
    const int leaving = same_text_ci(job.action, "leave") && same_text_ci(job.id, g_social.view.party);
    if (valid && leaving)
        g_social.leaving = 1;
    if (valid)
        __builtin_memcpy(token, g_live.users[0].token, sizeof(token));
    live_host_unlock();
    if (!valid)
        return;
    char path[64], body[512], reply[24000] = {0};
    sbuf out;
    sb_init(&out, path, sizeof(path));
    sb_str(&out, "/xlive/v1/social/");
    sb_str(&out, job.action);
    sb_init(&out, body, sizeof(body));
    sb_str(&out, "{\"to\":\"");
    sb_hex64(&out, job.target);
    sb_str(&out, "\",\"id\":");
    sb_json_str(&out, job.id);
    sb_str(&out, ",\"text\":");
    sb_json_str(&out, job.text);
    sb_str(&out, "}");
    int status = live_http_request_auth("POST", path, body, token, reply, sizeof(reply));
    live_host_lock();
    valid = social_current(job.owner, job.generation);
    if (valid && leaving && status != 200)
        g_social.leaving = 0;
    live_host_unlock();
    if (!valid)
        return;
    if (status != 200) {
        char detail[96] = {0};
        account_json_string(reply, "detail", detail, sizeof(detail));
        guide_toast_post(GUIDE_TOAST_NOTICE, "Could not complete request",
                         detail[0] ? detail : "Check your Live connection.", "", "");
        return;
    }
    social_update(reply, job.owner, job.generation, 0);
    if (leaving) {
        live_host_lock();
        g_social.leaving = 0;
        live_host_unlock();
    }
    if (same_text_ci(job.action, "send") || same_text_ci(job.action, "invite"))
        guide_toast_post(GUIDE_TOAST_FRIEND, same_text_ci(job.action, "send") ? "Message Sent" : "Party Invite Sent",
                         "", "", "");
}

void live_social_action(const char *action, u64 owner, u64 target, const char *id, const char *text)
{
    if (same_text_ci(action, "local_start") || same_text_ci(action, "local_leave") ||
        same_text_ci(action, "local_chat")) {
        port_profile_user_info profile;
        if (!port_profile_user(0, &profile) || profile.kind != PORT_SIGNIN_PROFILE ||
            !port_profile_user_owns_xuid(0, owner)) return;
        live_host_lock();
        if (!g_social.view.members && !g_social.key[0]) {
            if (same_text_ci(action, "local_start")) {
                g_social.local_profile = profile.xuid;
                g_social.local_channel = XHV_PARTY_MUTED;
            } else if (g_social.local_profile == profile.xuid) {
                if (same_text_ci(action, "local_leave")) {
                    g_social.local_profile = 0;
                    g_social.local_channel = XHV_GAME_CHAT;
                } else {
                    g_social.local_channel = g_social.local_channel ? XHV_GAME_CHAT : XHV_PARTY_MUTED;
                }
            }
            xhv_party_channel(g_social.local_channel);
        }
        live_host_unlock();
        guide_social_updated();
        return;
    }
    social_job job = {0};
    live_host_lock();
    live_social_view *v = &g_social.view;
    if (!social_secure() || !owner || owner != v->owner || !social_current(owner, g_social.generation)) {
        live_host_unlock();
        return;
    }
    if (same_text_ci(action, "channel") || same_text_ci(action, "mic") || same_text_ci(action, "mute")) {
        if (v->channel == XHV_GAME_LISTEN_ONLY && same_text_ci(action, "channel")) {
            social_stop_locked(0);
        } else if (v->connected && same_text_ci(id, v->party)) {
            if (same_text_ci(action, "channel"))
                v->channel = v->channel ? XHV_GAME_CHAT : g_social.mic_muted ? XHV_PARTY_MUTED : XHV_PARTY_CHAT;
            else if (same_text_ci(action, "mic") && v->channel) {
                g_social.mic_muted ^= 1;
                v->channel = g_social.mic_muted ? XHV_PARTY_MUTED : XHV_PARTY_CHAT;
            } else if (same_text_ci(action, "mute"))
                for (unsigned i = 0; i < v->members; i++)
                    if (v->member[i].xuid == target)
                        v->member[i].muted ^= 1;
            ++g_social.channel_epoch;
            xhv_party_channel(v->channel);
        }
        live_host_unlock();
        guide_social_updated();
        return;
    }
    job.owner = owner;
    job.target = target;
    job.generation = g_social.generation;
    live_host_unlock();
    sbuf out;
    sb_init(&out, job.action, sizeof(job.action));
    sb_str(&out, action);
    sb_init(&out, job.id, sizeof(job.id));
    sb_str(&out, id);
    sb_init(&out, job.text, sizeof(job.text));
    sb_str(&out, text);
    port_live_post(social_job_run, &job, sizeof(job));
}
