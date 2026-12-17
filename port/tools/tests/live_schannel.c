// Windows-only client for live_schannel.py. Run without arguments to check
// credential selection offline. Schannel and CryptoAPI do the actual TLS work.
#include "../../sdk/online/live_windows.c"

#define WIN32_LEAN_AND_MEAN
#define SECURITY_WIN32
#define SCHANNEL_USE_BLACKLISTS
#include <windows.h>
#include <winternl.h>
#include <security.h>
#include <schannel.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "line %d: %s\n", __LINE__, #test); exit(1); } } while (0)

// The port declares the public ABI itself. Compare with the host SDK in this test.
_Static_assert(sizeof(sch_credentials) == sizeof(SCH_CREDENTIALS), "SCH_CREDENTIALS size");
_Static_assert(sizeof(sch_credentials_v4) == sizeof(SCHANNEL_CRED), "SCHANNEL_CRED size");
_Static_assert(offsetof(sch_credentials_v4, protocols) == offsetof(SCHANNEL_CRED, grbitEnabledProtocols), "protocols");
_Static_assert(offsetof(sch_credentials_v4, flags) == offsetof(SCHANNEL_CRED, dwFlags), "flags");

static int pages, attempts, freed, v5_logs, fallback_logs, use_openssl, openssl_logs;
PORT_MS_ABI int port_config_use_openssl(void) { return use_openssl; }

void lan_host_log(const char *line)
{
    if (use_openssl) {
        CHECK(!strcmp(line, "live: HTTPS using OpenSSL (Beta) with Windows certificate validation"));
        CHECK(++openssl_logs == 1);
        return;
    }
    if (!strcmp(line, "live: HTTPS using Windows Schannel v5 credentials")) {
        CHECK(++v5_logs == 1);
        return;
    }
    CHECK(!strcmp(line, "live: HTTPS Schannel v5 credentials rejected, trying v4 with TLS 1.2"));
    CHECK(++fallback_logs == 1);
}

unsigned long long lan_host_microseconds(void) { return GetTickCount64() * 1000ull; }
void *lan_host_pages_alloc(unsigned int size)
{
    void *p = calloc(1, size);
    CHECK(p);
    pages++;
    return p;
}
void lan_host_pages_free(void *p, unsigned int size)
{
    (void)size;
    pages--;
    free(p);
}

static __typeof__(g_tls.AcquireCredentialsHandleA) real_acquire;
static __typeof__(g_tls.FreeCredentialsHandle) real_free;
static long v5_status;
static int reject_v4;

static long __stdcall acquire(char *principal, char *provider, unsigned long use, void *id, void *data,
    void *get_key, void *arg, sec_handle *handle, void *expiry)
{
    const DWORD flags = SCH_USE_STRONG_CRYPTO | SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    CHECK(!strcmp(provider, UNISP_NAME_A) && use == SECPKG_CRED_OUTBOUND);
    if (++attempts == 1) {
        const SCH_CREDENTIALS *cred = data;
        CHECK(cred->dwVersion == SCH_CREDENTIALS_VERSION && cred->dwFlags == flags);
        CHECK(!cred->cTlsParameters && !cred->pTlsParameters);
        if (v5_status)
            return v5_status;
    } else {
        const SCHANNEL_CRED *cred = data;
        CHECK(attempts == 2 && v5_status);
        CHECK(cred->dwVersion == SCHANNEL_CRED_VERSION && cred->dwFlags == flags);
        CHECK(cred->grbitEnabledProtocols == SP_PROT_TLS1_2_CLIENT);
        if (reject_v4)
            return SEC_E_UNKNOWN_CREDENTIALS;
    }
    long status = real_acquire(principal, provider, use, id, data, get_key, arg, handle, expiry);
    if (attempts == 1)
        v5_status = status;
    if (status)
        fprintf(stderr, "Schannel v%lu returned 0x%08lx\n", *(DWORD *)data, (DWORD)status);
    return status;
}

static long __stdcall release(sec_handle *handle)
{
    freed++;
    return real_free(handle);
}

static void check_failure(long status, int expected_attempts)
{
    live_host_tls *tls = (live_host_tls *)1;
    attempts = 0;
    v5_status = status;
    reject_v4 = 1;
    const char *error = live_host_tls_connect(LIVE_HOST_NO_SOCKET, "localhost", NULL, 100, &tls);
    CHECK(error && strstr(error, "Schannel credentials") && !tls);
    CHECK(attempts == expected_attempts && !freed && !pages);
}

int main(int argc, char **argv)
{
    CHECK(schannel_load());
    real_acquire = g_tls.AcquireCredentialsHandleA;
    real_free = g_tls.FreeCredentialsHandle;
    g_tls.AcquireCredentialsHandleA = acquire;
    g_tls.FreeCredentialsHandle = release;
    if (argc == 2 && !strcmp(argv[1], "unavailable")) {
        use_openssl = 1;
        live_host_tls *tls = NULL;
        const char *error = live_host_tls_connect(LIVE_HOST_NO_SOCKET, "localhost", NULL, 100, &tls);
        CHECK(error && strstr(error, "OpenSSL unavailable") && !tls && !attempts && !pages && !openssl_logs);
        CHECK(!GetModuleHandleW(L"libcrypto-3-x64.dll") && !GetModuleHandleW(L"libssl-3-x64.dll"));
        return 0;
    }
    if (argc == 1) {
        // An explicit CA file must never silently fall back to system trust.
        live_host_tls *tls = (live_host_tls *)1;
        const char *error = live_host_tls_connect(LIVE_HOST_NO_SOCKET, "localhost", "missing-ca.pem", 100, &tls);
        CHECK(error && strstr(error, "trusted CA file") && !tls && !attempts && !pages);
        check_failure(SEC_E_INSUFFICIENT_MEMORY, 1);
        check_failure(SEC_E_INTERNAL_ERROR, 1);
        check_failure(SEC_E_ALGORITHM_MISMATCH, 1);
        CHECK(!fallback_logs);
        check_failure(SEC_E_UNKNOWN_CREDENTIALS, 2);
        check_failure(SEC_E_UNSUPPORTED_FUNCTION, 2);
        check_failure(SEC_E_INVALID_PARAMETER, 2);
        CHECK(fallback_logs == 1);

        // Also report what this Windows installation actually accepts, without a server.
        attempts = reject_v4 = 0;
        v5_status = 0;
        sec_handle handle;
        CHECK(schannel_acquire_credentials(&handle));
        CHECK(g_tls.FreeCredentialsHandle(&handle) == 0);
        printf("Windows selected Schannel v%d credentials.\n", attempts == 1 ? 5 : 4);
        return 0;
    }

    CHECK(argc == 5);
    use_openssl = !strcmp(argv[2], "openssl");
    v5_status = !strcmp(argv[2], "v4") ? SEC_E_UNKNOWN_CREDENTIALS : 0;
    const int disconnect = !strcmp(argv[4], "disconnect");
    const char *ca = disconnect || !strcmp(argv[4], "system") ? NULL : argv[4];
    live_host_socket sock;
    CHECK(live_host_tcp_open(1, &sock) == LIVE_HOST_OK);
    int rc = live_host_tcp_connect(sock, 0x7f000001, (unsigned short)atoi(argv[1]));
    if (rc == LIVE_HOST_IN_PROGRESS)
        rc = live_host_tcp_wait_connect(sock, 3000);
    CHECK(rc == LIVE_HOST_OK);

    live_host_tls *tls = NULL;
    const char *error = live_host_tls_connect(sock, argv[3], ca, 3000, &tls);
    if (use_openssl && !openssl_logs && error)
        fprintf(stderr, "%s\n", error);
    CHECK(attempts == (use_openssl ? 0 : v5_status ? 2 : 1));
    CHECK(fallback_logs == (attempts == 2));
    CHECK(v5_logs == (attempts == 1));
    CHECK(openssl_logs == use_openssl);
    CHECK(!!GetModuleHandleW(L"libssl-3-x64.dll") == use_openssl);
    if (disconnect) {
        CHECK(error && strstr(error, "TLS handshake failed") && !tls);
    } else if (ca && !strcmp(argv[3], "localhost")) {
        if (error)
            fprintf(stderr, "%s\n", error);
        CHECK(!error && tls);
        CHECK(!!tls->ssl == use_openssl);
        CHECK(!use_openssl || tls->ssl_verified == 1);
        CHECK(live_host_tls_send(tls, "ping", 4) == 4);
        char reply[4];
        CHECK(live_host_tls_recv(tls, reply, 2) == 2 && live_host_tls_pending(tls));
        CHECK(live_host_tls_recv(tls, reply + 2, 2) == 2 && !memcmp(reply, "pong", 4));
        live_host_tls_close(tls);
    } else {
        CHECK(error && strstr(error, "certificate or hostname verification failed") && !tls);
    }
    live_host_tcp_close(sock);
    CHECK(freed == !use_openssl && !pages);
    return 0;
}
