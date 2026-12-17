// OpenSSL 3 client for Windows Live HTTPS. Socket BIO adapted from HaloLover02's PR #35.
// The port builds without OpenSSL or Windows SDK headers. Resolve only the public ABI.
PORT_HOST_IMPORT(unsigned long, GetModuleFileNameW, 12, (void *module, unsigned short *path, unsigned long size));
PORT_HOST_IMPORT(void *, GetModuleHandleW, 4, (const unsigned short *name));
PORT_HOST_IMPORT(void *, LoadLibraryExW, 12, (const unsigned short *path, void *file, unsigned long flags));
PORT_HOST_IMPORT(int, FreeLibrary, 4, (void *module));

#define OPENSSL_FUNCTIONS(F) \
    F(ssl, int, OPENSSL_init_ssl, (unsigned long long, const void *)) \
    F(ssl, const void *, TLS_client_method, (void)) \
    F(ssl, void *, SSL_CTX_new, (const void *)) \
    F(ssl, void, SSL_CTX_free, (void *)) \
    F(ssl, void, SSL_CTX_set_verify, (void *, int, int (*)(int, void *))) \
    F(ssl, void, SSL_CTX_set_cert_verify_callback, (void *, int (*)(void *, void *), void *)) \
    F(ssl, void *, SSL_new, (void *)) \
    F(ssl, void, SSL_free, (void *)) \
    F(ssl, long, SSL_ctrl, (void *, int, long, void *)) \
    F(ssl, unsigned long long, SSL_set_options, (void *, unsigned long long)) \
    F(ssl, void, SSL_set_bio, (void *, void *, void *)) \
    F(ssl, int, SSL_connect, (void *)) \
    F(ssl, long, SSL_get_verify_result, (const void *)) \
    F(ssl, int, SSL_get_error, (const void *, int)) \
    F(ssl, int, SSL_write, (void *, const void *, int)) \
    F(ssl, int, SSL_has_pending, (const void *)) \
    F(ssl, int, SSL_read, (void *, void *, int)) \
    F(crypto, unsigned int, OPENSSL_version_major, (void)) \
    F(crypto, void, ERR_clear_error, (void)) \
    F(crypto, void *, X509_STORE_CTX_get0_cert, (const void *)) \
    F(crypto, void *, X509_STORE_CTX_get0_untrusted, (const void *)) \
    F(crypto, void, X509_STORE_CTX_set_error, (void *, int)) \
    F(crypto, int, OPENSSL_sk_num, (const void *)) \
    F(crypto, void *, OPENSSL_sk_value, (const void *, int)) \
    F(crypto, int, i2d_X509, (const void *, unsigned char **)) \
    F(crypto, void *, BIO_new, (const void *)) \
    F(crypto, int, BIO_get_new_index, (void)) \
    F(crypto, void *, BIO_meth_new, (int, const char *)) \
    F(crypto, void, BIO_meth_free, (void *)) \
    F(crypto, int, BIO_meth_set_read, (void *, int (*)(void *, char *, int))) \
    F(crypto, int, BIO_meth_set_write, (void *, int (*)(void *, const char *, int))) \
    F(crypto, int, BIO_meth_set_ctrl, (void *, long (*)(void *, int, long, void *))) \
    F(crypto, void, BIO_set_data, (void *, void *)) \
    F(crypto, void *, BIO_get_data, (void *)) \
    F(crypto, void, BIO_set_init, (void *, int)) \
    F(crypto, void, BIO_set_flags, (void *, int)) \
    F(crypto, void, BIO_clear_flags, (void *, int))

static struct {
#define OSSL_MEMBER(lib, type, name, params) type (*name) params;
    OPENSSL_FUNCTIONS(OSSL_MEMBER)
#undef OSSL_MEMBER
    void *socket_bio;
} g_ssl;

enum { BIO_READ = 1, BIO_WRITE = 2, BIO_RETRY = 8, BIO_RETRY_FLAGS = 15, BIO_FLUSH = 11 };
enum { SSL_WANT_READ = 2, SSL_WANT_WRITE = 3, SSL_ZERO_RETURN = 6 };

static int ossl_bio_result(void *bio, int result, int direction)
{
    g_ssl.BIO_clear_flags(bio, BIO_RETRY_FLAGS);
    if (result == LIVE_HOST_WOULD_BLOCK)
        g_ssl.BIO_set_flags(bio, BIO_RETRY | direction);
    return result < 0 ? -1 : result;
}

static int ossl_bio_read(void *bio, char *buffer, int size)
{
    live_host_tls *tls = g_ssl.BIO_get_data(bio);
    return ossl_bio_result(bio, live_host_tcp_recv(tls->sock, buffer, size), BIO_READ);
}

static int ossl_bio_write(void *bio, const char *buffer, int size)
{
    live_host_tls *tls = g_ssl.BIO_get_data(bio);
    return ossl_bio_result(bio, live_host_tcp_send(tls->sock, buffer, size), BIO_WRITE);
}

static long ossl_bio_ctrl(void *bio, int cmd, long arg, void *ptr)
{
    (void)bio;
    (void)arg;
    (void)ptr;
    return cmd == BIO_FLUSH;
}

static int ossl_bind(void *crypto, void *ssl)
{
#define OSSL_LOAD(lib, type, name, params) if (!(*(void **)&g_ssl.name = host_GetProcAddress(lib, #name))) return 0;
    OPENSSL_FUNCTIONS(OSSL_LOAD)
#undef OSSL_LOAD
    if (g_ssl.OPENSSL_init_ssl(0x80 /* OPENSSL_INIT_NO_LOAD_CONFIG */, 0) != 1 ||
        g_ssl.OPENSSL_version_major() != 3)
        return 0;
    int index = g_ssl.BIO_get_new_index();
    void *bio = index >= 0 ? g_ssl.BIO_meth_new(index | 0x0400 /* BIO_TYPE_SOURCE_SINK */, "Live TCP") : 0;
    if (bio && g_ssl.BIO_meth_set_read(bio, ossl_bio_read) && g_ssl.BIO_meth_set_write(bio, ossl_bio_write) &&
        g_ssl.BIO_meth_set_ctrl(bio, ossl_bio_ctrl)) {
        g_ssl.socket_bio = bio;
        return 1;
    }
    if (bio)
        g_ssl.BIO_meth_free(bio);
    return 0;
}

// Resolve both libraries from the package's bin\openssl directory, relative to
// bin\halo3.exe. Do not let a preloaded namesake satisfy libssl's crypto import.
static int ossl_load_pair(void)
{
    static const unsigned short crypto_name[] = L"libcrypto-3-x64.dll";
    static const unsigned short ssl_name[] = L"libssl-3-x64.dll";
    static const unsigned short folder[] = L"openssl\\";
    if (host_GetModuleHandleW(crypto_name) || host_GetModuleHandleW(ssl_name))
        return 0;
    enum { capacity = 32768, search_flags = 0x100 | 0x800 }; // DLL_LOAD_DIR | SYSTEM32
    unsigned short *path = lan_host_pages_alloc(capacity * sizeof(*path));
    if (!path)
        return 0;
    unsigned long dir = host_GetModuleFileNameW(0, path, capacity);
    void *crypto = 0, *ssl = 0;
    if (dir && dir < capacity) {
        while (dir && path[dir - 1] != '\\' && path[dir - 1] != '/')
            --dir;
        if (dir && dir + (sizeof(folder) + sizeof(crypto_name)) / sizeof(*path) <= capacity) {
            __builtin_memcpy(path + dir, folder, sizeof(folder));
            dir += sizeof(folder) / sizeof(*path) - 1;
            __builtin_memcpy(path + dir, crypto_name, sizeof(crypto_name));
            crypto = host_LoadLibraryExW(path, 0, search_flags);
            if (crypto) {
                __builtin_memcpy(path + dir, ssl_name, sizeof(ssl_name));
                ssl = host_LoadLibraryExW(path, 0, search_flags);
            }
        }
    }
    lan_host_pages_free(path, capacity * sizeof(*path));
    if (ssl && ossl_bind(crypto, ssl))
        return 1; // Used for the process lifetime, like the Schannel entry points.
    if (ssl)
        host_FreeLibrary(ssl);
    if (crypto)
        host_FreeLibrary(crypto);
    return 0;
}

static int openssl_load(void)
{
    static void *lock;
    static int loaded;
    host_AcquireSRWLockExclusive(&lock);
    if (!loaded) {
        loaded = ossl_load_pair() ? 1 : -1;
        if (loaded > 0)
            lan_host_log("live: HTTPS using OpenSSL (Beta) with Windows certificate validation");
    }
    host_ReleaseSRWLockExclusive(&lock);
    return loaded > 0;
}

// Convert peer certificates to a temporary CryptoAPI store. These are chain
// candidates only. Trust still comes from the system or the selected private CA.
static int ossl_add_cert(void *store, const void *x509, const cert_context **out)
{
    int bytes = x509 ? g_ssl.i2d_X509(x509, 0) : 0;
    if (bytes <= 0)
        return 0;
    unsigned char *der = lan_host_pages_alloc((unsigned int)bytes);
    if (!der)
        return 0;
    unsigned char *p = der;
    int ok = g_ssl.i2d_X509(x509, &p) == bytes &&
        g_tls.CertAddEncodedCertificateToStore(store, 1 /* X509_ASN_ENCODING */, der, (unsigned long)bytes,
            4 /* CERT_STORE_ADD_ALWAYS */, out);
    lan_host_pages_free(der, (unsigned int)bytes);
    return ok;
}

static int ossl_verify_peer(void *chain, void *arg)
{
    live_host_tls *tls = arg;
    void *leaf = g_ssl.X509_STORE_CTX_get0_cert(chain);
    void *others = g_ssl.X509_STORE_CTX_get0_untrusted(chain);
    void *store = g_tls.CertOpenStore((const char *)2 /* CERT_STORE_PROV_MEMORY */, 0, 0, 0, 0);
    const cert_context *cert = 0;
    int ok = store && ossl_add_cert(store, leaf, &cert);
    int count = others ? g_ssl.OPENSSL_sk_num(others) : 0;
    for (int i = 0; ok && i < count; ++i) {
        void *other = g_ssl.OPENSSL_sk_value(others, i);
        if (other != leaf)
            ok = ossl_add_cert(store, other, 0);
    }
    ok = ok && cert && verify_server_certificate(tls, cert);
    if (cert)
        g_tls.CertFreeCertificateContext(cert);
    if (store)
        g_tls.CertCloseStore(store, 0);
    g_ssl.X509_STORE_CTX_set_error(chain, ok ? 0 : 50 /* X509_V_ERR_APPLICATION_VERIFICATION */);
    tls->ssl_verified = ok ? 1 : -1;
    return ok;
}

enum { OSSL_CONNECT, OSSL_READ, OSSL_WRITE };

static int ossl_io(live_host_tls *tls, int operation, void *buffer, int size)
{
    unsigned long long deadline = tls_deadline(tls);
    for (;;) {
        g_ssl.ERR_clear_error(); // SSL_get_error requires an empty error queue before the operation.
        int n = operation == OSSL_CONNECT ? g_ssl.SSL_connect(tls->ssl) :
            operation == OSSL_READ ? g_ssl.SSL_read(tls->ssl, buffer, size) : g_ssl.SSL_write(tls->ssl, buffer, size);
        if (n > 0)
            return n;
        int err = g_ssl.SSL_get_error(tls->ssl, n);
        if (err == SSL_ZERO_RETURN)
            return 0; // authenticated close_notify
        if (err != SSL_WANT_READ && err != SSL_WANT_WRITE)
            return LIVE_HOST_FAILED;
        if (!tls_wait(tls, err == SSL_WANT_READ, deadline))
            return LIVE_HOST_FAILED;
    }
}

static int is_ipv4_literal(const char *s)
{
    int dots = 0;
    for (; *s; s++) {
        if (*s == '.')
            dots++;
        else if (*s < '0' || *s > '9')
            return 0;
    }
    return dots == 3;
}

static const char *openssl_connect(live_host_tls *tls)
{
    if (!openssl_load())
        return "live: HTTPS OpenSSL unavailable. Repair the Windows package or select Windows (Schannel) and restart.";
    void *ctx = g_ssl.SSL_CTX_new(g_ssl.TLS_client_method());
    if (!ctx)
        return "live: HTTPS could not initialize OpenSSL";
    g_ssl.SSL_CTX_set_verify(ctx, 1 /* SSL_VERIFY_PEER */, 0);
    g_ssl.SSL_CTX_set_cert_verify_callback(ctx, ossl_verify_peer, tls);
    tls->ssl = g_ssl.SSL_new(ctx);
    g_ssl.SSL_CTX_free(ctx); // SSL_new retains a reference.
    if (!tls->ssl || g_ssl.SSL_ctrl(tls->ssl, 123 /* SET_MIN_PROTO_VERSION */, 0x303 /* TLS 1.2 */, 0) != 1)
        return "live: HTTPS could not configure OpenSSL";
    g_ssl.SSL_set_options(tls->ssl, 1ull << 30 /* SSL_OP_NO_RENEGOTIATION */);
    if (!is_ipv4_literal(tls->host) &&
        g_ssl.SSL_ctrl(tls->ssl, 55 /* SET_TLSEXT_HOSTNAME */, 0, tls->host) != 1)
        return "live: HTTPS could not set the OpenSSL server name";
    void *bio = g_ssl.BIO_new(g_ssl.socket_bio);
    if (!bio)
        return "live: HTTPS could not initialize the OpenSSL socket";
    g_ssl.BIO_set_data(bio, tls);
    g_ssl.BIO_set_init(bio, 1);
    g_ssl.SSL_set_bio(tls->ssl, bio, bio);
    int connected = ossl_io(tls, OSSL_CONNECT, 0, 0) == 1;
    if (tls->ssl_verified < 0 || (connected && (tls->ssl_verified != 1 || g_ssl.SSL_get_verify_result(tls->ssl))))
        return "live: HTTPS OpenSSL certificate or hostname verification failed";
    return connected ? 0 : "live: HTTPS OpenSSL TLS handshake failed";
}
