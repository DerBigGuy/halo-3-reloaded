// python -B port/tools/tests/startup_motd.py
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/online/lan.h"
#include "../../sdk/online/live.h"
#include "../../sdk/xam/guide_ingame.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
static struct {
    char activity[PORT_LIVE_ACTIVITY_MAX], look[PORT_LIVE_LOOK_MAX], last_notice_id[64];
    int activity_seconds;
} g_live;
static struct { int open; guide_request request; } g_guide;
static int visible = 1, interactive = 1, wanted = 1, signed_in = 1, busy, opens, alerts;
static int status = 200, asked, outstanding;
static u64 clock_us = 1000;
static const char *reply;

#define NOTICE "\"notice\":{\"id\":\"a\",\"text\":\"Join now\"}"
#define BODY "\"title\":\"Community night\",\"body64\":\"Sm9zw6kgaG9zdHMhCkpvaW4gdXMgfG4gYXQgMTk6MDAu\""
static const char popup[] = "{" NOTICE ",\"startupMotd\":{" BODY ",\"broadcastId\":\"a\",\"validForMs\":10}}";
static const char heartbeat[] = "{" NOTICE "}";

static u64 lan_host_microseconds(void) { return clock_us; }
static void live_host_lock(void) {}
static void live_host_unlock(void) {}
static void *lan_host_pages_alloc(u32 n) { ++outstanding; return calloc(1, n); }
static void lan_host_pages_free(void *p, u32 n) { assert(n && p); --outstanding; free(p); }
unsigned int port_lan_title_xnaddr(void *p) { (void)p; return 0; }
static int live_http_request_auth(const char *method, const char *path, const char *body, const char *token,
                                  char *out, unsigned int cap)
{
    assert(!strcmp(method, "POST") && !strcmp(path, "/xlive/v1/players"));
    asked = strstr(body, "\"startupMotd\":true") != NULL;
    assert(!asked || (token && *token && strstr(body, "\"newInstance\":true")));
    assert(asked ? cap > 81920 : cap == 1024);
    assert(strlen(reply) < cap);
    memcpy(out, reply, strlen(reply) + 1);
    return status;
}

PORT_MS_ABI int guide_toast_post(int kind, const char *title, const char *text, const char *detail, const char *hint)
{
    assert(kind == GUIDE_TOAST_NOTICE && *title && *text && detail && hint);
    return ++alerts;
}
int guide_ingame_live(void) { return visible; }
int guide_ingame_wanted(void) { return wanted; }
int guide_interactive(void) { return interactive; }
PORT_MS_ABI int guide_showing(void) { return g_guide.open; }
int port_live_user_signed_in(u32 user) { return signed_in && user <= 1; }
u64 port_live_user_xuid(u32 user) { return user == 1 ? 42 : 23; }
#define GUIDE_ERROR_SUCCESS 0
PORT_MS_ABI unsigned int guide_open(const guide_request *request)
{
    if (busy) return 5;
    assert(!g_guide.open);
    g_guide.request = *request;
    g_guide.open = 1;
    ++opens;
    return GUIDE_ERROR_SUCCESS;
}
typedef int guide_effects;
static void effects_init(guide_effects *fx) { *fx = 0; }
static void guide_lock(void) {}
static void guide_unlock(void) {}
static void run_effects(guide_effects *fx) { (void)fx; }
static void end_request(guide_effects *fx, int result, unsigned long value)
{
    assert(fx && result == GUIDE_RESULT_CANCELLED && !value);
    g_guide.open = 0;
}
static void copy(char *to, unsigned cap, const char *from)
{
    assert(strlen(from) < cap);
    memcpy(to, from, strlen(from) + 1);
}

#include "startup_client.inl"

static void player(int first, const char *response)
{
    reply = response;
    assert(register_player_for(42, "Tester", "token", first) == (status == 200 ? 0 : -1));
    assert(!outstanding);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *scenario = argv[1];
    port_guide_startup_motd_update(1);
    assert(!opens);
    reply = "{}";
    assert(register_player_for(99, "Guest", NULL, 1) == 0 && !asked);
    if (!strcmp(scenario, "early-exit")) {
        assert(motd_begin() && !motd_begin());
        port_guide_startup_motd_update(0);
        char pending[sizeof(popup)];
        memcpy(pending, popup, sizeof(pending));
        motd_finish(pending, 42, 1);
        assert(!port_live_startup_motd() && !motd_begin());
    } else if (!strcmp(scenario, "window")) {
        wanted = 0;
        player(1, heartbeat);
        assert(!asked && alerts == 1);
    } else if (!strcmp(scenario, "automatic")) {
        interactive = 0;
        player(1, popup);
        assert(asked && alerts == 0);
        port_guide_startup_motd_update(1);
        player(0, heartbeat);
        assert(!asked && alerts == 1);
    } else if (!strcmp(scenario, "legacy")) {
        player(1, heartbeat);
        assert(asked && alerts == 1 && !port_live_startup_motd());
        player(1, heartbeat);
        assert(!asked && alerts == 1);
    } else if (!strcmp(scenario, "invalid")) {
        player(1, "{" NOTICE ",\"startupMotd\":{\"title\":\"Bad\",\"body64\":\"AAAA\"}}");
        assert(!port_live_startup_motd() && alerts == 1);
    } else if (!strcmp(scenario, "text")) {
        player(1, "{\"startupMotd\":{" BODY ",\"image\":\"??\"}}");
        assert(port_live_startup_motd() && !port_live_startup_motd()->jpeg_size);
        port_guide_startup_motd_update(1);
        assert(opens == 1);
        return 0;
    } else {
        status = 503;
        player(1, "{}");
        assert(asked && !port_live_startup_motd());
        status = 200;
        static char large[MOTD_RESPONSE_CAP];
        sbuf response;
        sb_init(&response, large, sizeof(large));
        sb_str(&response, "{" NOTICE ",\"startupMotd\":{" BODY ",\"image\":\"");
        for (unsigned i = 0; i < 81920; ++i) sb_char(&response, '/');
        sb_str(&response, "\",\"broadcastId\":\"a\",\"validForMs\":10}}");
        player(1, large);
        const port_startup_motd *message = port_live_startup_motd();
        assert(asked && message && !alerts && message->jpeg_size == 61440 && message->jpeg[61439] == 255);
        player(1, heartbeat);
        assert(!asked && !alerts);
        if (!strcmp(scenario, "cancel")) {
            port_guide_startup_motd_update(0);
            player(0, heartbeat);
            player(0, heartbeat);
            assert(alerts == 1);
        } else if (!strcmp(scenario, "expiry")) {
            clock_us += 10000;
            assert(!port_live_startup_motd());
        } else {
            visible = 0; port_guide_startup_motd_update(1); visible = 1;
            signed_in = 0; port_guide_startup_motd_update(1); signed_in = 1;
            g_guide.open = 1; port_guide_startup_motd_update(1); g_guide.open = 0;
            busy = 1; port_guide_startup_motd_update(1); busy = 0;
            assert(!opens);
            port_guide_startup_motd_update(1);
            const guide_request *box = &g_guide.request;
            assert(opens == 1 && box->kind == GUIDE_KIND_MESSAGE_BOX && box->user == 1);
            assert(box->flags == GUIDE_MESSAGE_STARTUP_MOTD && !strcmp(box->title, "Community night"));
            assert(!strcmp(box->text, "Jos\xc3\xa9 hosts!\nJoin us |n at 19:00."));
            assert(box->button_count == 1 && !strcmp(box->buttons[0], "Continue"));
            clock_us += 10000;
            assert(port_live_startup_motd() == message);
            if (!strcmp(scenario, "other-dialog")) {
                g_guide.open = 0;
                port_guide_startup_motd_update(1);
                assert(!g_guide.open);
                g_guide.open = 1;
                g_guide.request.flags = 0;
            }
            port_guide_startup_motd_update(0);
            assert(g_guide.open == !strcmp(scenario, "other-dialog"));
            player(0, heartbeat);
            assert(!alerts && opens == 1);
            player(0, "{\"notice\":{\"id\":\"b\",\"text\":\"Maintenance\"}}");
            assert(alerts == 1);
            return 0;
        }
    }
    port_guide_startup_motd_update(1);
    assert(!opens);
    return 0;
}
