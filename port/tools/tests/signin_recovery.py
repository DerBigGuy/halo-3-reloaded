"""Run the production sign-in scheduler with a fake clock, worker and service."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
live = (root / "port/sdk/online/live.c").read_text()
header = (root / "port/sdk/online/live.h").read_text()


def section(start, end, source=live):
    at = source.index(start)
    return source[at:source.index(end, at)] + "\n"


def function(start):
    return section(start, "\n}") + "}\n"


src = """
#include <assert.h>
#include <string.h>
typedef unsigned int u32;
typedef unsigned long long u64;
#define PORT_MS_ABI
#define LIVE_HOST_FOREVER 0
#define PORT_PROFILE_GAMERTAG_MAX 15
#define LIVE_ACCOUNT_PATH_MAX 512
#define LIVE_TOKEN_CAPACITY 128
#define PORT_SIGNIN_PROFILE 1
"""
src += section("typedef enum port_live_auth_status", "// During Guide creation", header)
src += section("enum { LIVE_AUTO_DISABLED", "static struct {")
src += section("static unsigned int str_len(", "static void sb_json_str(")
src += function("static int same_text_ci(")
src += function("static int selected_player_matches(")
src += "\n".join(line for line in live.splitlines() if line.startswith("#define LIVE_SIGNIN_RETRY")) + "\n"
src += function("static u32 retry_delay_ms(")
src += r"""
static struct {
    live_user users[4];
    int started, signin_running, signin_queued;
    u32 signin_failures;
    u64 signin_retry_us;
} g_live;
typedef struct { int kind; char name[16]; } port_profile_user_info;
typedef struct { char gamertag[16]; } live_account;
static int worker, attempts, notifications, finished, locked;
static u64 now;
static port_live_auth_status response;
static void (*pending)(const void *);
static int port_live_startup(void);
static int port_live_enabled(void) { return 1; }
static void live_host_lock(void) { assert(!locked); locked=1; }
static void live_host_unlock(void) { assert(locked); locked=0; }
static void live_host_wait(int n) { (void)n; assert(0); }
static void live_host_wake_all(void) {}
static int on_live_worker(void) { return worker; }
static u64 lan_host_microseconds(void) { return now; }
static const char *lan_host_getenv(const char *key) {
    return !strcmp(key,"RECOMPLAUNCHER") ? "1" : "TestPlayer";
}
static void port_live_post(void (*fn)(const void *), const void *p, unsigned size) {
    (void)p; (void)size; assert(!pending && !locked); pending=fn;
}
static int port_profile_user(unsigned u, port_profile_user_info *info) {
    if (u) return 0;
    info->kind=PORT_SIGNIN_PROFILE;
    memcpy(info->name,"TestPlayer",11);
    return 1;
}
static int read_account(const char *p,live_account *a) { (void)p; (void)a; assert(0); return 0; }
static int authenticate_user(u32 u,u32 gen,const char *profile,const char *name,
    const char *path,const char *selected) {
    assert(!locked && !u && !path && gen==g_live.users[u].generation);
    assert(selected_player_matches(selected,profile,name));
    ++attempts;
    live_user *user=&g_live.users[u];
    user->connecting=0;
    user->auth.status=response;
    if (response!=PORT_LIVE_AUTH_OK) return -1;
    user->signed_in=g_live.started=1;
    g_live.signin_failures=0;
    return 0;
}
static void port_xam_signin_changed(unsigned long bits) {
    assert(!locked && bits==1 && g_live.started); ++notifications;
}
static void port_live_finish_signin(unsigned u) { assert(!u); ++finished; }
static void port_achievements_sync(unsigned u) { (void)u; assert(0); }
"""
src += section("static PORT_MS_ABI void signin_job(", "static void clear_live_user(")
src += r"""
static void drain(void) {
    assert(pending);
    void (*fn)(const void *)=pending;
    pending=0; worker=1; fn(0); worker=0;
}
int main(void) {
    live_user *p=&g_live.users[0];
    p->auto_signin=LIVE_AUTO_CONFIGURED;
    response=PORT_LIVE_AUTH_UNREACHABLE;
    assert(port_live_startup()==-1 && attempts==1 && !notifications);
    assert(port_live_startup()==-1 && !pending);
    now=g_live.signin_retry_us;
    assert(port_live_startup()==-1 && pending);
    assert(port_live_startup()==-1 && attempts==1);
    response=PORT_LIVE_AUTH_OK;
    drain();
    assert(attempts==2 && notifications==1 && finished==1);
    assert(port_live_startup()==0 && notifications==1);
    memset(&g_live,0,sizeof(g_live));
    p->generation=3;
    p->auth.status=PORT_LIVE_AUTH_PROFILE_HAS_ACCOUNT;
    assert(!retry_guide_profile(p,3,"TestPlayer","TestPlayer","TestPlayer",now));
    assert(!signin_transient(PORT_LIVE_AUTH_TOKEN_REJECTED));
    assert(!signin_transient(PORT_LIVE_AUTH_GAMERTAG_TAKEN));
    p->auth.status=PORT_LIVE_AUTH_SERVER_ERROR;
    assert(!retry_guide_profile(p,2,"TestPlayer","TestPlayer","TestPlayer",now));
    assert(!retry_guide_profile(p,3,"TestPlayer","Other","TestPlayer",now));
    assert(!retry_guide_profile(p,3,"TestPlayer","TestPlayer","Other",now));
    assert(retry_guide_profile(p,3,"TestPlayer","TestPlayer","TestPlayer",now));
    assert(p->enabled && p->auto_signin && g_live.signin_retry_us>now);
    now=g_live.signin_retry_us;
    assert(port_live_startup()==-1 && pending);
    response=PORT_LIVE_AUTH_RATE_LIMITED;
    drain();
    assert(attempts==3 && g_live.signin_retry_us>now && notifications==1);
    now=g_live.signin_retry_us;
    assert(port_live_startup()==-1 && pending);
    p->auto_signin=LIVE_AUTO_DISABLED; ++p->generation;
    drain();
    assert(attempts==3 && notifications==1 && !pending);
}
"""
with tempfile.TemporaryDirectory() as folder:
    exe = Path(folder) / "signin.exe"
    subprocess.run(["clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-", "-o", exe],
                   input=src, text=True, check=True)
    subprocess.run([exe], check=True)
