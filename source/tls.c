#include "tls.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "log.h"
#include "util.h"

#define CONNECT_TIMEOUT_MS 15000
#define STALL_SECONDS 30          // No data for this long: the transfer fails.
#define HEADER_MAX 32768
#define REDIRECTS_MAX 8
#define READ_BUFFER 16384
#define GOOD_CLOCK 1704067200     // 2024-01-01: a clock before this isn't set.

static const char *const DNS_SERVERS[] = {"1.1.1.1", "8.8.8.8", "9.9.9.9"};

static char g_ca_path[KM_PATH_MAX] = "romfs:/cacert.pem";
static mbedtls_x509_crt g_cas;
static bool g_cas_tried, g_cas_ok;
static pthread_mutex_t g_cas_lock = PTHREAD_MUTEX_INITIALIZER;

void tlsSetCaPath(const char *path)
{
    strCopy(g_ca_path, sizeof(g_ca_path), path);
}

static bool loadCas(void)
{
    pthread_mutex_lock(&g_cas_lock);
    if (!g_cas_tried) {
        g_cas_tried = true;
        mbedtls_x509_crt_init(&g_cas);
        int rc = mbedtls_x509_crt_parse_file(&g_cas, g_ca_path);
        g_cas_ok = rc >= 0 && g_cas.version != 0;
        logLine("tls: root certificates from %s: %s (%d)", g_ca_path, g_cas_ok ? "loaded" : "FAILED", rc);
    }
    bool ok = g_cas_ok;
    pthread_mutex_unlock(&g_cas_lock);
    return ok;
}

// ---------------------------------------------------------------- addresses

bool tlsParseUrl(const char *url, char *host, size_t host_size, int *port, char *path, size_t path_size)
{
    if (strncasecmp(url, "https://", 8) != 0)
        return false;
    const char *h = url + 8;
    size_t n = strcspn(h, "/?#");
    const char *colon = memchr(h, ':', n);
    size_t host_len = colon ? (size_t)(colon - h) : n;
    if (!host_len || host_len >= host_size)
        return false;
    memcpy(host, h, host_len);
    host[host_len] = '\0';
    *port = 443;
    if (colon) {
        *port = atoi(colon + 1);
        if (*port <= 0 || *port > 65535)
            return false;
    }
    const char *rest = h + n;
    if (*rest == '#' || !*rest)
        rest = "/";
    size_t rest_len = strcspn(rest, "#");
    bool query_only = *rest == '?';
    if (rest_len + (query_only ? 1 : 0) >= path_size)
        return false;
    snprintf(path, path_size, "%s%.*s", query_only ? "/" : "", (int)rest_len, rest);
    for (const char *c = host; *c; c++)
        if (*c <= ' ' || *c == '@')
            return false;
    for (const char *c = path; *c; c++)
        if ((unsigned char)*c <= ' ')
            return false;
    return true;
}

static size_t dnsName(unsigned char *out, size_t room, const char *host)
{
    size_t at = 0;
    const char *p = host;
    while (*p) {
        size_t n = strcspn(p, ".");
        if (!n || n > 63 || at + n + 2 > room)
            return 0;
        out[at++] = (unsigned char)n;
        memcpy(out + at, p, n);
        at += n;
        p += n;
        if (*p == '.')
            p++;
    }
    if (at + 1 > room)
        return 0;
    out[at++] = 0;
    return at;
}

// Skips a (possibly compressed) name; returns the offset after it, 0 if bad.
static size_t dnsSkipName(const unsigned char *msg, size_t size, size_t at)
{
    for (int guard = 0; guard < 128 && at < size; guard++) {
        unsigned char len = msg[at];
        if (len == 0)
            return at + 1;
        if ((len & 0xC0) == 0xC0)
            return at + 2 <= size ? at + 2 : 0;
        at += 1 + len;
    }
    return 0;
}

bool tlsDnsQuery(const char *server, const char *host, unsigned char addr[4])
{
    unsigned char query[300], answer[1500];
    unsigned short id = (unsigned short)(time(NULL) ^ (uintptr_t)host);
    memset(query, 0, 12);
    query[0] = (unsigned char)(id >> 8);
    query[1] = (unsigned char)id;
    query[2] = 0x01;  // recursion desired
    query[5] = 1;     // one question
    size_t n = dnsName(query + 12, sizeof(query) - 16, host);
    if (!n)
        return false;
    size_t qlen = 12 + n;
    query[qlen++] = 0;
    query[qlen++] = 1;  // A
    query[qlen++] = 0;
    query[qlen++] = 1;  // IN
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return false;
    struct timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    bool ok = false;
    if (inet_pton(AF_INET, server, &to.sin_addr) == 1 &&
        sendto(fd, query, qlen, 0, (struct sockaddr *)&to, sizeof(to)) == (ssize_t)qlen) {
        ssize_t got = recv(fd, answer, sizeof(answer), 0);
        if (got >= 12 && answer[0] == query[0] && answer[1] == query[1] && (answer[3] & 0x0F) == 0) {
            size_t size = (size_t)got;
            int questions = answer[4] << 8 | answer[5], answers = answer[6] << 8 | answer[7];
            size_t at = 12;
            for (int i = 0; i < questions && at; i++) {
                at = dnsSkipName(answer, size, at);
                at = at && at + 4 <= size ? at + 4 : 0;
            }
            for (int i = 0; i < answers && at && !ok; i++) {
                at = dnsSkipName(answer, size, at);
                if (!at || at + 10 > size)
                    break;
                int type = answer[at] << 8 | answer[at + 1];
                size_t rdlen = (size_t)(answer[at + 8] << 8 | answer[at + 9]);
                at += 10;
                if (at + rdlen > size)
                    break;
                if (type == 1 && rdlen == 4) {
                    memcpy(addr, answer + at, 4);
                    ok = true;
                }
                at += rdlen;
            }
        }
    }
    close(fd);
    return ok;
}

static bool resolve(const char *host, struct in_addr *out)
{
    if (inet_pton(AF_INET, host, out) == 1)
        return true;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
        *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
        freeaddrinfo(res);
        return true;
    }
    for (size_t i = 0; i < sizeof(DNS_SERVERS) / sizeof(DNS_SERVERS[0]); i++) {
        unsigned char a[4];
        if (tlsDnsQuery(DNS_SERVERS[i], host, a)) {
            memcpy(&out->s_addr, a, 4);
            logLine("tls: %s looked up with %s", host, DNS_SERVERS[i]);
            return true;
        }
    }
    return false;
}

static int connectTo(struct in_addr addr, int port, const volatile bool *cancel)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons((unsigned short)port);
    to.sin_addr = addr;
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(fd, (struct sockaddr *)&to, sizeof(to));
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc != 0) {
        int waited = 0;
        for (;;) {
            struct pollfd p = {fd, POLLOUT, 0};
            int r = poll(&p, 1, 250);
            if (r > 0)
                break;
            waited += 250;
            if (r < 0 || waited >= CONNECT_TIMEOUT_MS || (cancel && *cancel)) {
                close(fd);
                return -1;
            }
        }
        int err = 0;
        socklen_t len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    struct timeval tv = {1, 0};  // Short, so cancelling is quick; stalls are counted above.
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

// ---------------------------------------------------------------- TLS

static int sendCb(void *ctx, const unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n = send(fd, buf, len, 0);
    if (n < 0)
        return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    return (int)n;
}

static int recvCb(void *ctx, unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n = recv(fd, buf, len, 0);
    if (n < 0)
        return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
    return (int)n;
}

static int entropySource(void *data, unsigned char *out, size_t len, size_t *olen)
{
    (void)data;
#ifdef __SWITCH__
    randomGet(out, len);
    *olen = len;
    return 0;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    size_t got = f ? fread(out, 1, len, f) : 0;
    if (f)
        fclose(f);
    *olen = got;
    return got == len ? 0 : MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
#endif
}

// A console whose clock isn't set can't judge dates: then only dates are let go.
static int verifyCb(void *data, mbedtls_x509_crt *crt, int depth, uint32_t *flags)
{
    (void)data, (void)crt, (void)depth;
    if (time(NULL) < GOOD_CLOCK)
        *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_FUTURE | MBEDTLS_X509_BADCERT_EXPIRED);
    return 0;
}

typedef struct {
    int fd;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_ssl_config conf;
    mbedtls_ssl_context ssl;
    bool ready;
    // Reading
    unsigned char buf[READ_BUFFER];
    size_t start, end;
    const volatile bool *cancel;
    char *error;
    size_t error_size;
} Conn;

static void connClose(Conn *c)
{
    if (c->ready)
        mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_ssl_free(&c->ssl);
    mbedtls_ssl_config_free(&c->conf);
    mbedtls_ctr_drbg_free(&c->drbg);
    mbedtls_entropy_free(&c->entropy);
    if (c->fd >= 0)
        close(c->fd);
    c->fd = -1;
    c->ready = false;
}

static bool fail(Conn *c, const char *text)
{
    if (c->error[0] == '\0')
        snprintf(c->error, c->error_size, "%s", text);
    return false;
}

static bool connOpen(Conn *c, const char *host, int port)
{
    c->fd = -1;
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_ssl_init(&c->ssl);
    if (c->cancel && *c->cancel)
        return fail(c, "Cancelled");
    if (!loadCas())
        return fail(c, "The root certificates couldn't be read");
    struct in_addr addr;
    if (!resolve(host, &addr))
        return fail(c, "No internet (the server's name couldn't be looked up)");
    c->fd = connectTo(addr, port, c->cancel);
    if (c->fd < 0)
        return fail(c, c->cancel && *c->cancel ? "Cancelled" : "The server can't be reached");
    static const char personal[] = "KaiMods";
    if (mbedtls_entropy_add_source(&c->entropy, entropySource, NULL, 32, MBEDTLS_ENTROPY_SOURCE_STRONG) != 0 ||
        mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy, (const unsigned char *)personal,
                              sizeof(personal) - 1) != 0)
        return fail(c, "The secure connection couldn't start (no random numbers)");
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return fail(c, "The secure connection couldn't start");
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf, &g_cas, NULL);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
    mbedtls_ssl_conf_verify(&c->conf, verifyCb, NULL);
    if (mbedtls_ssl_setup(&c->ssl, &c->conf) != 0 || mbedtls_ssl_set_hostname(&c->ssl, host) != 0)
        return fail(c, "The secure connection couldn't start");
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, sendCb, recvCb, NULL);
    time_t started = time(NULL);
    for (;;) {
        int rc = mbedtls_ssl_handshake(&c->ssl);
        if (rc == 0)
            break;
        if (c->cancel && *c->cancel)
            return fail(c, "Cancelled");
        if ((rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) &&
            time(NULL) - started < STALL_SECONDS)
            continue;
        uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
        char text[160];
        if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || (flags && flags != (uint32_t)-1)) {
            char why[120] = "";
            mbedtls_x509_crt_verify_info(why, sizeof(why), "", flags);
            why[strcspn(why, "\n")] = '\0';
            logLine("tls: %s: certificate not trusted: %s", host, why);
            return fail(c, "The server's certificate isn't trusted");
        }
        mbedtls_strerror(rc, text, sizeof(text));
        logLine("tls: %s: handshake failed: %s (-0x%04X)", host, text, (unsigned)-rc);
        return fail(c, "The secure connection failed");
    }
    c->ready = true;
    return true;
}

static bool connWrite(Conn *c, const char *data, size_t len)
{
    time_t started = time(NULL);
    while (len) {
        int n = mbedtls_ssl_write(&c->ssl, (const unsigned char *)data, len);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
            started = time(NULL);
            continue;
        }
        if (c->cancel && *c->cancel)
            return fail(c, "Cancelled");
        if ((n == MBEDTLS_ERR_SSL_WANT_WRITE || n == MBEDTLS_ERR_SSL_WANT_READ) &&
            time(NULL) - started < STALL_SECONDS)
            continue;
        return fail(c, "The connection broke while sending");
    }
    return true;
}

// Reads more into the buffer: >0 bytes added, 0 at the end, -1 on failure.
static int connFill(Conn *c)
{
    if (c->start == c->end)
        c->start = c->end = 0;
    if (c->end == sizeof(c->buf)) {
        if (!c->start)
            return fail(c, "An answer line is too long"), -1;
        memmove(c->buf, c->buf + c->start, c->end - c->start);
        c->end -= c->start;
        c->start = 0;
    }
    if (c->cancel && *c->cancel)  // Checked before every read, even when the data arrives quickly.
        return fail(c, "Cancelled"), -1;
    time_t started = time(NULL);
    for (;;) {
        int n = mbedtls_ssl_read(&c->ssl, c->buf + c->end, sizeof(c->buf) - c->end);
        if (n > 0) {
            c->end += (size_t)n;
            return n;
        }
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
            return 0;
        if (c->cancel && *c->cancel)
            return fail(c, "Cancelled"), -1;
        if ((n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) &&
            time(NULL) - started < STALL_SECONDS)
            continue;
        if (n == MBEDTLS_ERR_NET_RECV_FAILED && c->end)
            return 0;  // Closed without a goodbye after sending everything.
        return fail(c, n == MBEDTLS_ERR_SSL_WANT_READ ? "The server stopped answering"
                                                      : "The connection broke"),
               -1;
    }
}

// One line ("...\r\n") into out, without the line end.
static bool connLine(Conn *c, char *out, size_t size)
{
    for (;;) {
        for (size_t i = c->start; i + 1 < c->end; i++) {
            if (c->buf[i] == '\r' && c->buf[i + 1] == '\n') {
                size_t n = i - c->start;
                if (n >= size)
                    return fail(c, "An answer line is too long");
                memcpy(out, c->buf + c->start, n);
                out[n] = '\0';
                c->start = i + 2;
                return true;
            }
        }
        int got = connFill(c);
        if (got <= 0)
            return got == 0 ? fail(c, "The answer ended too early") : false;
    }
}

typedef struct {
    TlsSink sink;
    void *user;
    TlsProgress progress;
    void *puser;
    long long done, total;
} Body;

// Passes up to n bytes (or everything until the end, n < 0) to the sink.
static bool connBody(Conn *c, Body *b, long long n)
{
    for (;;) {
        size_t have = c->end - c->start;
        if (n >= 0 && have > (unsigned long long)n)
            have = (size_t)n;
        if (have) {
            if (!b->sink(c->buf + c->start, have, b->user))
                return fail(c, "Stopped");
            c->start += have;
            b->done += (long long)have;
            if (n >= 0)
                n -= (long long)have;
            if (b->progress && !b->progress(b->done, b->total, b->puser))
                return fail(c, "Cancelled");
        }
        if (n == 0)
            return true;
        int got = connFill(c);
        if (got < 0)
            return false;
        if (got == 0)
            return n < 0 ? true : fail(c, "The answer ended too early");
    }
}

typedef struct {
    long status;
    long long length;  // -1: not given
    bool chunked;
    char location[600];
} Head;

static bool readHead(Conn *c, Head *h)
{
    memset(h, 0, sizeof(*h));
    h->length = -1;
    char line[2048];
    size_t total = 0;
    if (!connLine(c, line, sizeof(line)))
        return false;
    if (strncmp(line, "HTTP/1.", 7) != 0 || strlen(line) < 12)
        return fail(c, "The server's answer isn't HTTP");
    h->status = strtol(line + 9, NULL, 10);
    for (;;) {
        if (!connLine(c, line, sizeof(line)))
            return false;
        total += strlen(line) + 2;
        if (total > HEADER_MAX)
            return fail(c, "The server's answer is too long");
        if (!line[0])
            return true;
        char *colon = strchr(line, ':');
        if (!colon)
            continue;
        *colon = '\0';
        char *value = colon + 1;
        while (*value == ' ' || *value == '\t')
            value++;
        if (!strcasecmp(line, "Content-Length"))
            h->length = strtoll(value, NULL, 10);
        else if (!strcasecmp(line, "Transfer-Encoding") && strFindCase(value, "chunked"))
            h->chunked = true;
        else if (!strcasecmp(line, "Location"))
            strCopy(h->location, sizeof(h->location), value);
    }
}

static bool readChunked(Conn *c, Body *b)
{
    char line[256];
    for (;;) {
        if (!connLine(c, line, sizeof(line)))
            return false;
        char *end = NULL;
        long long size = strtoll(line, &end, 16);
        if (end == line || size < 0)
            return fail(c, "The server's answer is garbled");
        if (size == 0) {
            do {  // Trailer lines, then the blank one.
                if (!connLine(c, line, sizeof(line)))
                    return false;
            } while (line[0]);
            return true;
        }
        if (!connBody(c, b, size) || !connLine(c, line, sizeof(line)))
            return false;
        if (line[0])
            return fail(c, "The server's answer is garbled");
    }
}

bool tlsGet(const char *url, const char *user_agent, TlsSink sink, void *user, TlsProgress progress, void *puser,
            const volatile bool *cancel, long *status, char *error, size_t error_size)
{
    return tlsRequest(url, user_agent, NULL, NULL, sink, user, progress, puser, cancel, status, error, error_size);
}

bool tlsRequest(const char *url, const char *user_agent, const char *headers, const char *body, TlsSink sink,
                void *user, TlsProgress progress, void *puser, const volatile bool *cancel, long *status, char *error,
                size_t error_size)
{
    error[0] = '\0';
    if (status)
        *status = 0;
    char current[1024];
    strCopy(current, sizeof(current), url);
    Conn *conn = malloc(sizeof(Conn));  // Large: on the heap.
    if (!conn) {
        snprintf(error, error_size, "Out of memory");
        return false;
    }
    for (int hop = 0; hop <= REDIRECTS_MAX; hop++) {
        char host[256], path[1024];
        int port;
        if (!tlsParseUrl(current, host, sizeof(host), &port, path, sizeof(path))) {
            snprintf(error, error_size, "Not a secure web address: %.80s", current);
            free(conn);
            return false;
        }
        Conn *c = conn;
        memset(c, 0, sizeof(*c));
        c->cancel = cancel;
        c->error = error;
        c->error_size = error_size;
        bool ok = connOpen(c, host, port);
        char request[4096];
        // Extra header lines come one per line ("Name: value\n"), sent with CRLF.
        char extra[2048] = "";
        size_t at = 0;
        for (const char *h = headers; h && *h;) {
            const char *nl = strchr(h, '\n');
            size_t len = nl ? (size_t)(nl - h) : strlen(h);
            if (len && at + len + 3 < sizeof(extra)) {
                memcpy(extra + at, h, len);
                at += len;
                memcpy(extra + at, "\r\n", 2);
                at += 2;
                extra[at] = '\0';
            }
            h = nl ? nl + 1 : h + len;
        }
        bool post = body != NULL && hop == 0;  // A redirect after a POST is followed with a GET.
        char length[96] = "";
        if (post)
            snprintf(length, sizeof(length), "Content-Type: application/json\r\nContent-Length: %zu\r\n",
                     strlen(body));
        int n = snprintf(request, sizeof(request),
                         "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: */*\r\n"
                         "Accept-Encoding: identity\r\nConnection: close\r\n%s%s\r\n",
                         post ? "POST" : "GET", path, host, user_agent, extra, length);
        Head head;
        ok = ok && n > 0 && (size_t)n < sizeof(request) && connWrite(c, request, (size_t)n) &&
             (!post || connWrite(c, body, strlen(body))) && readHead(c, &head);
        if (ok && head.status >= 300 && head.status < 400 && head.location[0]) {
            // Somewhere else: an absolute address, or a path on this server.
            char next[1024];
            if (!strncasecmp(head.location, "https://", 8))
                strCopy(next, sizeof(next), head.location);
            else if (!strncmp(head.location, "//", 2))
                snprintf(next, sizeof(next), "https:%s", head.location);
            else if (head.location[0] == '/')
                snprintf(next, sizeof(next), "https://%s%s", host, head.location);
            else
                next[0] = '\0';
            connClose(c);
            if (!next[0]) {
                snprintf(error, error_size, "The server sent us to an address that isn't secure");
                free(conn);
                return false;
            }
            strCopy(current, sizeof(current), next);
            continue;
        }
        if (ok && status)
            *status = head.status;
        if (ok && (head.status < 200 || head.status >= 300)) {
            snprintf(error, error_size, "The server answered %ld", head.status);
            ok = false;
        }
        if (ok) {
            Body b = {sink, user, progress, puser, 0, head.length > 0 ? head.length : 0};
            if (head.chunked)
                ok = readChunked(c, &b);
            else
                ok = connBody(c, &b, head.length);
        }
        connClose(c);
        free(conn);
        return ok;
    }
    free(conn);
    snprintf(error, error_size, "Too many redirects");
    return false;
}

long tlsDechunk(char *data, size_t size)
{
    size_t in = 0, out = 0;
    for (;;) {
        char *end = NULL;
        if (in >= size)
            return -1;
        long long n = strtoll(data + in, &end, 16);
        if (end == data + in || n < 0)
            return -1;
        char *crlf = strstr(end, "\r\n");
        if (!crlf || (size_t)(crlf - data) >= size)
            return -1;
        in = (size_t)(crlf - data) + 2;
        if (n == 0)
            return (long)out;
        if (in + (size_t)n + 2 > size || data[in + n] != '\r' || data[in + n + 1] != '\n')
            return -1;
        memmove(data + out, data + in, (size_t)n);
        out += (size_t)n;
        in += (size_t)n + 2;
    }
}
