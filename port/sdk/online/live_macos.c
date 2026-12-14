// port/sdk/online (macOS host): TCP, DNS, thread and file primitives for the Live client (live_host.h).
// Every socket / DNS call is resolved through dlsym(RTLD_NEXT) so it never binds to the game's Xbox Winsock
// definitions in winsock_offline.cpp.
#define _GNU_SOURCE
#include "live_host.h"
#include "lan_host.h"

#include <Security/Security.h>
#include <Security/SecureTransport.h>
#include <arpa/inet.h>

#include <dlfcn.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../runtime/macos_compat.h"

static struct {
    int resolved;
    int (*socket)(int, int, int);
    int (*connect)(int, const struct sockaddr *, socklen_t);
    ssize_t (*send)(int, const void *, size_t, int);
    ssize_t (*recv)(int, void *, size_t, int);
    int (*setsockopt)(int, int, int, const void *, socklen_t);
    int (*getsockopt)(int, int, int, void *, socklen_t *);
    int (*shutdown)(int, int);
    int (*close)(int);
    int (*poll)(struct pollfd *, nfds_t, int);
    int (*getaddrinfo)(const char *, const char *, const struct addrinfo *, struct addrinfo **);
    void (*freeaddrinfo)(struct addrinfo *);
} g_lh;

static pthread_mutex_t g_live_mutex = PTHREAD_MUTEX_INITIALIZER;

int live_host_startup(void)
{
    if (g_lh.resolved)
        return 0;
#define LH_RESOLVE(name)                                                                                               \
    if ((*(void **)&g_lh.name = dlsym(RTLD_NEXT, #name)) == 0)                                                          \
        return -1;
    LH_RESOLVE(socket)
    LH_RESOLVE(connect)
    LH_RESOLVE(send)
    LH_RESOLVE(recv)
    LH_RESOLVE(setsockopt)
    LH_RESOLVE(getsockopt)
    LH_RESOLVE(shutdown)
    LH_RESOLVE(close)
    LH_RESOLVE(poll)
    LH_RESOLVE(getaddrinfo)
    LH_RESOLVE(freeaddrinfo)
#undef LH_RESOLVE
    g_lh.resolved = 1;
    return 0;
}

int live_host_resolve(const char *host, unsigned int *ipv4_out)
{
    if (!g_lh.resolved && live_host_startup() != 0)
        return -1;
    struct addrinfo hints;
    __builtin_memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = 0;
    if (g_lh.getaddrinfo(host, 0, &hints, &res) != 0 || res == 0)
        return -1;
    const struct sockaddr_in *in = (const struct sockaddr_in *)res->ai_addr;
    *ipv4_out = __builtin_bswap32(in->sin_addr.s_addr);
    g_lh.freeaddrinfo(res);
    return 0;
}

int live_host_tcp_open(int nonblocking, live_host_socket *sock_out)
{
    *sock_out = LIVE_HOST_NO_SOCKET;
    if (!g_lh.resolved && live_host_startup() != 0)
        return LIVE_HOST_FAILED;
    int flags = SOCK_STREAM | SOCK_CLOEXEC | (nonblocking ? SOCK_NONBLOCK : 0);
    int s = g_lh.socket(AF_INET, flags, IPPROTO_TCP);
    if (s < 0)
        return LIVE_HOST_FAILED;
    fcntl(s, F_SETFD, FD_CLOEXEC);
    if (nonblocking)
        fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    int on = 1;
    g_lh.setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    *sock_out = s;
    return LIVE_HOST_OK;
}

int live_host_tcp_set_nonblocking(live_host_socket sock, int nonblocking)
{
    int flags = fcntl((int)sock, F_GETFL, 0);
    if (flags < 0)
        return LIVE_HOST_FAILED;
    if (nonblocking)
        flags |= O_NONBLOCK;
    else
        flags &= ~O_NONBLOCK;
    return fcntl((int)sock, F_SETFL, flags) == 0 ? LIVE_HOST_OK : LIVE_HOST_FAILED;
}

int live_host_tcp_connect(live_host_socket sock, unsigned int ipv4, unsigned short port)
{
    struct sockaddr_in addr;
    __builtin_memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = __builtin_bswap16(port);
    addr.sin_addr.s_addr = __builtin_bswap32(ipv4);
    int r;
    do
        r = g_lh.connect((int)sock, (const struct sockaddr *)&addr, sizeof(addr));
    while (r < 0 && errno == EINTR);
    if (r == 0)
        return LIVE_HOST_OK;
    if (errno == EINPROGRESS || errno == EALREADY || errno == EWOULDBLOCK)
        return LIVE_HOST_IN_PROGRESS;
    return LIVE_HOST_FAILED;
}

int live_host_tcp_send(live_host_socket sock, const void *data, int size)
{
    ssize_t n;
    do
        n = g_lh.send((int)sock, data, (size_t)size, MSG_NOSIGNAL);
    while (n < 0 && errno == EINTR);
    if (n >= 0)
        return (int)n;
    if (errno == EAGAIN || errno == EWOULDBLOCK)
        return LIVE_HOST_WOULD_BLOCK;
    return LIVE_HOST_FAILED;
}

int live_host_tcp_recv(live_host_socket sock, void *buffer, int size)
{
    ssize_t n;
    do
        n = g_lh.recv((int)sock, buffer, (size_t)size, 0);
    while (n < 0 && errno == EINTR);
    if (n > 0)
        return (int)n;
    if (n == 0)
        return 0;
    if (errno == EAGAIN || errno == EWOULDBLOCK)
        return LIVE_HOST_WOULD_BLOCK;
    return LIVE_HOST_FAILED;
}

int live_host_tcp_poll(live_host_socket sock, int *readable, int *writable, int *error)
{
    struct pollfd p = { (int)sock, POLLIN | POLLOUT, 0 };
    int r;
    do
        r = g_lh.poll(&p, 1, 0);
    while (r < 0 && errno == EINTR);
    if (r < 0)
        return LIVE_HOST_FAILED;
    if (readable)
        *readable = (p.revents & (POLLIN | POLLHUP | POLLERR)) != 0;
    if (writable)
        *writable = (p.revents & POLLOUT) != 0;
    if (error) {
        int so_err = 0;
        socklen_t len = sizeof(so_err);
        if ((p.revents & POLLERR) != 0)
            *error = 1;
        else if (g_lh.getsockopt((int)sock, SOL_SOCKET, SO_ERROR, &so_err, &len) == 0 && so_err != 0)
            *error = 1;
        else
            *error = 0;
    }
    return LIVE_HOST_OK;
}

int live_host_tcp_wait_connect(live_host_socket sock, unsigned int timeout_ms)
{
    struct pollfd p = { (int)sock, POLLOUT, 0 };
    int r;
    do
        r = g_lh.poll(&p, 1, (int)timeout_ms);
    while (r < 0 && errno == EINTR);
    if (r <= 0)
        return LIVE_HOST_FAILED;
    int so_err = 0;
    socklen_t len = sizeof(so_err);
    if (g_lh.getsockopt((int)sock, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0 || so_err != 0)
        return LIVE_HOST_FAILED;
    return LIVE_HOST_OK;
}

int live_host_tcp_wait_readable(live_host_socket sock, unsigned int timeout_ms)
{
    struct pollfd p = { (int)sock, POLLIN, 0 };
    int r;
    do
        r = g_lh.poll(&p, 1, (int)timeout_ms);
    while (r < 0 && errno == EINTR);
    if (r < 0)
        return LIVE_HOST_FAILED;
    return r > 0 ? 1 : 0;
}

int live_host_tcp_pending(live_host_socket sock, unsigned int *bytes_out)
{
    int avail = 0;
    if (ioctl((int)sock, FIONREAD, &avail) != 0)
        return LIVE_HOST_FAILED;
    *bytes_out = avail > 0 ? (unsigned int)avail : 0;
    return LIVE_HOST_OK;
}

int live_host_tcp_shutdown(live_host_socket sock, int how)
{
    return g_lh.shutdown((int)sock, how) == 0 ? LIVE_HOST_OK : LIVE_HOST_FAILED;
}

void live_host_tcp_close(live_host_socket sock)
{
    if (sock != LIVE_HOST_NO_SOCKET)
        g_lh.close((int)sock);
}

// Secure Transport can use the Live client's existing nonblocking socket and the macOS trust store.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct live_host_tls {
    SSLContextRef ssl;
    live_host_socket sock;
    unsigned int timeout_ms;
    unsigned long long deadline;
};

static void tls_begin_io(live_host_tls *tls)
{
    tls->deadline = lan_host_microseconds() + tls->timeout_ms * 1000ull;
}

static int tls_wait(const live_host_tls *tls, short events)
{
    struct pollfd p = { (int)tls->sock, events, 0 };
    for (;;) {
        unsigned long long now = lan_host_microseconds();
        if (now >= tls->deadline)
            return LIVE_HOST_WOULD_BLOCK;
        int ready = g_lh.poll(&p, 1, (int)((tls->deadline - now + 999) / 1000));
        if (ready > 0)
            return LIVE_HOST_OK;
        if (ready == 0)
            return LIVE_HOST_WOULD_BLOCK;
        if (errno != EINTR)
            return LIVE_HOST_FAILED;
    }
}

static OSStatus tls_socket_read(SSLConnectionRef connection, void *data, size_t *length)
{
    const live_host_tls *tls = connection;
    const size_t requested = *length;
    *length = 0;
    if (requested == 0)
        return noErr;
    const int n = live_host_tcp_recv(tls->sock, data, (int)requested);
    if (n == 0)
        return errSSLClosedNoNotify;
    if (n < 0)
        return n == LIVE_HOST_WOULD_BLOCK ? errSSLWouldBlock : errSSLClosedAbort;
    *length = (size_t)n;
    return *length == requested ? noErr : errSSLWouldBlock;
}

static OSStatus tls_socket_write(SSLConnectionRef connection, const void *data, size_t *length)
{
    const live_host_tls *tls = connection;
    const size_t requested = *length;
    *length = 0;
    // Finish the encrypted write within this call. If it times out after a partial write,
    // the request must fail rather than retrying the same plaintext on another connection.
    while (*length < requested) {
        const int n = live_host_tcp_send(tls->sock, (const char *)data + *length, (int)(requested - *length));
        if (n > 0)
            *length += (size_t)n;
        else if (n != LIVE_HOST_WOULD_BLOCK || tls_wait(tls, POLLOUT) != LIVE_HOST_OK)
            return errSSLClosedAbort;
    }
    return noErr;
}

static CFArrayRef tls_read_anchors(const char *file)
{
    FILE *input = fopen(file, "rb");
    if (!input)
        return NULL;
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    int ok = data != NULL;
    unsigned char bytes[4096];
    size_t count;
    while (ok && (count = fread(bytes, 1, sizeof(bytes), input)) != 0)
        CFDataAppendBytes(data, bytes, (CFIndex)count);
    ok = ok && !ferror(input);
    fclose(input);

    CFArrayRef items = NULL;
    SecExternalFormat format = kSecFormatUnknown;
    SecExternalItemType type = kSecItemTypeCertificate;
    if (ok)
        ok = SecItemImport(data, NULL, &format, &type, 0, NULL, NULL, &items) == errSecSuccess;
    if (data)
        CFRelease(data);
    if (!items)
        return NULL;
    const CFIndex size = CFArrayGetCount(items);
    for (CFIndex i = 0; ok && i < size; ++i)
        ok = CFGetTypeID(CFArrayGetValueAtIndex(items, i)) == SecCertificateGetTypeID();
    if (ok && size > 0)
        return items;
    CFRelease(items);
    return NULL;
}

static int tls_verify_peer(SSLContextRef ssl, const char *hostname, CFArrayRef anchors)
{
    SecTrustRef trust = NULL;
    if (SSLCopyPeerTrust(ssl, &trust) != errSecSuccess || !trust)
        return 0;
    CFStringRef name = CFStringCreateWithCString(NULL, hostname, kCFStringEncodingUTF8);
    SecPolicyRef policy = name ? SecPolicyCreateSSL(true, name) : NULL;
    int valid = policy && SecTrustSetPolicies(trust, policy) == errSecSuccess;
    if (valid && anchors)
        valid = SecTrustSetAnchorCertificates(trust, anchors) == errSecSuccess &&
                SecTrustSetAnchorCertificatesOnly(trust, true) == errSecSuccess;
    if (valid)
        valid = SecTrustEvaluateWithError(trust, NULL);
    if (policy)
        CFRelease(policy);
    if (name)
        CFRelease(name);
    CFRelease(trust);
    return valid;
}

static const char *tls_handshake(live_host_tls *tls, const char *host, CFArrayRef anchors)
{
    int verified = 0;
    tls_begin_io(tls);
    for (;;) {
        const OSStatus status = SSLHandshake(tls->ssl);
        if (status == noErr && verified)
            return NULL;
        if (status == errSSLPeerAuthCompleted) {
            verified = tls_verify_peer(tls->ssl, host, anchors);
            if (!verified)
                return "live: HTTPS certificate or hostname verification failed";
        } else if (status != errSSLWouldBlock || tls_wait(tls, POLLIN) != LIVE_HOST_OK) {
            return "live: HTTPS TLS handshake failed";
        }
    }
}

const char *live_host_tls_connect(live_host_socket sock, const char *host, const char *ca_file,
    unsigned int timeout_ms, live_host_tls **out)
{
    *out = NULL;
    CFArrayRef anchors = ca_file ? tls_read_anchors(ca_file) : NULL;
    if (ca_file && !anchors)
        return "live: HTTPS could not read the configured CA certificates";

    live_host_tls *tls = calloc(1, sizeof(*tls));
    if (!tls) {
        if (anchors)
            CFRelease(anchors);
        return "live: HTTPS out of memory";
    }
    tls->sock = sock;
    tls->timeout_ms = timeout_ms;
    tls->ssl = SSLCreateContext(NULL, kSSLClientSide, kSSLStreamType);
    struct in_addr ip;
    const int ip_literal = inet_pton(AF_INET, host, &ip) == 1;
    const char *error = "live: HTTPS could not configure Secure Transport";
    if (tls->ssl && SSLSetIOFuncs(tls->ssl, tls_socket_read, tls_socket_write) == noErr &&
        SSLSetConnection(tls->ssl, tls) == noErr &&
        SSLSetProtocolVersionMin(tls->ssl, kTLSProtocol12) == noErr &&
        SSLSetSessionOption(tls->ssl, kSSLSessionOptionBreakOnServerAuth, true) == noErr &&
        (ip_literal || SSLSetPeerDomainName(tls->ssl, host, strlen(host)) == noErr))
        error = tls_handshake(tls, host, anchors);
    if (anchors)
        CFRelease(anchors);
    if (error) {
        live_host_tls_close(tls);
        return error;
    }
    *out = tls;
    return NULL;
}

int live_host_tls_send(live_host_tls *tls, const void *data, int size)
{
    tls_begin_io(tls);
    size_t processed = 0;
    const OSStatus status = SSLWrite(tls->ssl, data, (size_t)size, &processed);
    return status == noErr ? (int)processed : LIVE_HOST_FAILED;
}

int live_host_tls_recv(live_host_tls *tls, void *buffer, int size)
{
    tls_begin_io(tls);
    for (;;) {
        size_t processed = 0;
        const OSStatus status = SSLRead(tls->ssl, buffer, (size_t)size, &processed);
        if (status == noErr || status == errSSLClosedGraceful || (status == errSSLWouldBlock && processed != 0))
            return (int)processed;
        if (status != errSSLWouldBlock)
            return LIVE_HOST_FAILED;
        const int ready = tls_wait(tls, POLLIN);
        if (ready != LIVE_HOST_OK)
            return ready;
    }
}

int live_host_tls_pending(live_host_tls *tls)
{
    size_t pending = 0;
    return SSLGetBufferedReadSize(tls->ssl, &pending) == noErr && pending != 0;
}

void live_host_tls_close(live_host_tls *tls)
{
    if (tls->ssl)
        CFRelease(tls->ssl);
    free(tls);
}

#pragma clang diagnostic pop

static pthread_cond_t g_live_condition;
static pthread_once_t g_live_condition_once = PTHREAD_ONCE_INIT;

static void live_condition_create(void)
{
    pthread_condattr_t attributes;
    pthread_condattr_init(&attributes);
    (void)attributes;
    pthread_cond_init(&g_live_condition, &attributes);
    pthread_condattr_destroy(&attributes);
}

void live_host_lock(void)
{
    pthread_once(&g_live_condition_once, live_condition_create);
    pthread_mutex_lock(&g_live_mutex);
}

void live_host_unlock(void) { pthread_mutex_unlock(&g_live_mutex); }

void live_host_wait(unsigned int timeout_ms)
{
    if (timeout_ms == LIVE_HOST_FOREVER) {
        pthread_cond_wait(&g_live_condition, &g_live_mutex);
        return;
    }
    struct timespec until;
    clock_gettime(PORT_COND_CLOCK, &until);
    until.tv_sec += timeout_ms / 1000u;
    until.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_sec++;
        until.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&g_live_condition, &g_live_mutex, &until);
}

void live_host_wake_all(void) { pthread_cond_broadcast(&g_live_condition); }

typedef struct {
    void (*entry)(void *);
    void *arg;
    unsigned int in_use;
} live_thread_start;

#define LIVE_THREAD_SLOTS 32u
static live_thread_start g_thread_slots[LIVE_THREAD_SLOTS];

static void *live_thread_trampoline(void *p)
{
    live_thread_start *s = (live_thread_start *)p;
    void (*entry)(void *) = s->entry;
    void *arg = s->arg;
    __atomic_store_n(&s->in_use, 0u, __ATOMIC_RELEASE);
    entry(arg);
    return 0;
}

int live_host_thread_start(void (*entry)(void *), void *arg)
{
    live_thread_start *slot = 0;
    for (unsigned int i = 0; i < LIVE_THREAD_SLOTS; i++) {
        if (__atomic_exchange_n(&g_thread_slots[i].in_use, 1u, __ATOMIC_ACQ_REL) == 0u) {
            slot = &g_thread_slots[i];
            break;
        }
    }
    if (slot == 0)
        return -1;
    slot->entry = entry;
    slot->arg = arg;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&th, &attr, live_thread_trampoline, slot);
    pthread_attr_destroy(&attr);
    if (r != 0) {
        __atomic_store_n(&slot->in_use, 0u, __ATOMIC_RELEASE);
        return -1;
    }
    return 0;
}

unsigned long live_host_thread_id(void) { return (unsigned long)pthread_self(); }

void live_host_sleep_ms(unsigned int ms)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&ts, 0);
}

int live_host_read_file(const char *path, char *buffer, unsigned int capacity)
{
    if (capacity == 0)
        return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    unsigned int total = 0;
    while (total + 1 < capacity) {
        ssize_t n = read(fd, buffer + total, capacity - 1 - total);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        total += (unsigned int)n;
    }
    buffer[total] = 0;
    g_lh.resolved ? g_lh.close(fd) : close(fd);
    return (int)total;
}

static unsigned int g_write_seq;

int live_host_write_file(const char *path, const char *data, unsigned int size)
{
    char temporary[1024];
    const unsigned int seq = __atomic_fetch_add(&g_write_seq, 1u, __ATOMIC_RELAXED);
    const int n = snprintf(temporary, sizeof(temporary), "%s.tmp.%u.%u", path, (unsigned int)getpid(), seq);
    if (n <= 0 || (size_t)n >= sizeof(temporary))
        return -1;
    int fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    unsigned int total = 0;
    while (total < size) {
        ssize_t w = write(fd, data + total, size - total);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            break;
        total += (unsigned int)w;
    }
    const int flushed = total == size && fchmod(fd, 0600) == 0 && fsync(fd) == 0;
    const int closed = (g_lh.resolved ? g_lh.close(fd) : close(fd)) == 0;
    if (flushed && closed && rename(temporary, path) == 0)
        return (int)total;
    unlink(temporary);
    return -1;
}

int live_host_make_directory(const char *path)
{
    if (mkdir(path, 0700) == 0)
        return 0;
    const int error = errno;
    struct stat info;
    return error == EEXIST && stat(path, &info) == 0 && S_ISDIR(info.st_mode) ? 0 : -1;
}

int live_host_remove_file(const char *path)
{
    return unlink(path) == 0 ? 0 : -1;
}

// ---- the search for the other game's account files (live.c) ----

int live_host_path_kind(const char *path)
{
    struct stat info;
    if (stat(path, &info) != 0)
        return 0;
    return S_ISDIR(info.st_mode) ? LIVE_HOST_ENTRY_FOLDER : LIVE_HOST_ENTRY_FILE;
}

int live_host_list_directory(const char *path, int (*visit)(void *context, const char *name, int kind), void *context)
{
    DIR *dir = opendir(path);
    if (dir == 0)
        return -1;
    const int fd = dirfd(dir);
    struct dirent *entry;
    while ((entry = readdir(dir)) != 0) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        struct stat info;
        if (fstatat(fd, entry->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0)
            continue;
        const int kind = S_ISLNK(info.st_mode) ? LIVE_HOST_ENTRY_LINK
            : S_ISDIR(info.st_mode)            ? LIVE_HOST_ENTRY_FOLDER
            : S_ISREG(info.st_mode)            ? LIVE_HOST_ENTRY_FILE
                                               : 0;
        if (kind && !visit(context, entry->d_name, kind))
            break;
    }
    closedir(dir);
    return 0;
}

int live_host_path_from_utf8(const char *utf8, char *out, unsigned int capacity)
{
    const size_t len = strlen(utf8);
    if (len >= capacity)
        return 0;
    memcpy(out, utf8, len + 1);
    return 1;
}
