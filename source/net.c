#include "net.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <curl/curl.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

#include "log.h"
#include "tls.h"
#include "util.h"

#define CONNECT_TIMEOUT_S 15L
#define STALL_TIMEOUT_S 30L
#define MAX_REDIRECTS 8L

struct NetClient {
    CURL *curl;
    const volatile bool *cancel;
};

static int g_users;

bool netInit(void)
{
    if (g_users > 0) {
        g_users++;
        return true;
    }
#ifdef __SWITCH__
    if (R_FAILED(socketInitializeDefault()))
        return false;
#endif
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
#ifdef __SWITCH__
        socketExit();
#endif
        return false;
    }
    g_users = 1;
    logLine("net: %s", curl_version());
    int online = netOnline();
    logLine("net: internet %s", online > 0 ? "connected" : online == 0 ? "NOT connected (offline or airplane mode)"
                                                                    : "state unknown");
    return true;
}

void netExit(void)
{
    if (g_users <= 0 || --g_users > 0)
        return;
    curl_global_cleanup();
#ifdef __SWITCH__
    socketExit();
#endif
}

NetClient *netClientOpen(void)
{
    NetClient *c = calloc(1, sizeof(*c));
    if (c)
        c->curl = curl_easy_init();
    if (c && !c->curl) {
        free(c);
        c = NULL;
    }
    return c;
}

void netClientSetCancel(NetClient *c, const volatile bool *cancel)
{
    if (c)
        c->cancel = cancel;
}

static int onCancelCheck(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un)
{
    (void)total, (void)now, (void)ut, (void)un;
    const volatile bool *cancel = user;
    return cancel && *cancel ? 1 : 0;
}

void netClientClose(NetClient *c)
{
    if (!c)
        return;
    curl_easy_cleanup(c->curl);
    free(c);
}

static void commonOptions(CURL *curl, const char *url, char *error)
{
    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    // An https address may not be sent on to plain http.
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS,
                     strncasecmp(url, "https://", 8) == 0 ? (long)CURLPROTO_HTTPS
                                                          : (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, NET_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, MAX_REDIRECTS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, CONNECT_TIMEOUT_S);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, STALL_TIMEOUT_S);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");  // gzip answers: less to download.
}

static const char *problemText(CURLcode rc, const char *curl_error)
{
    switch (rc) {
    case CURLE_COULDNT_RESOLVE_HOST: return "No internet (the server's name couldn't be looked up)";
    case CURLE_COULDNT_CONNECT: return "The server can't be reached";
    case CURLE_OPERATION_TIMEDOUT: return "The server didn't answer in time";
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR: return "The server's certificate isn't trusted";
    case CURLE_SSL_CONNECT_ERROR: return "The secure connection failed";
    default: return curl_error[0] ? curl_error : curl_easy_strerror(rc);
    }
}

typedef struct {
    NetResponse *out;
    size_t max;
    bool too_big;
} TextSink;

static size_t onText(char *data, size_t one, size_t count, void *user)
{
    TextSink *s = user;
    size_t n = one * count;
    if (s->out->size + n > s->max) {
        s->too_big = true;
        return 0;
    }
    char *grown = realloc(s->out->data, s->out->size + n + 1);
    if (!grown)
        return 0;
    memcpy(grown + s->out->size, data, n);
    s->out->size += n;
    grown[s->out->size] = '\0';
    s->out->data = grown;
    return n;
}

// ---------------------------------------------------------------- the fallback
//
// curl uses the console's own TLS and DNS services. When those fail (they may
// not be open to homebrew), KaiMods' own client (tls.c) takes over: it asks
// public DNS servers directly and does TLS itself. Once it has worked, it's
// tried first.

static volatile bool g_own_first;

// Failures of the connection itself (not of the server's answer).
static bool transportFailed(CURLcode rc)
{
    switch (rc) {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ENGINE_INITFAILED:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_ISSUER_ERROR:
    case CURLE_FAILED_INIT:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING: return true;
    default: return false;
    }
}

int netOnline(void)
{
#ifdef __SWITCH__
    static bool tried, ready;
    if (!tried) {
        tried = true;
        ready = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    }
    if (!ready)
        return -1;
    NifmInternetConnectionType type;
    u32 strength = 0;
    NifmInternetConnectionStatus status;
    if (R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status)))
        return status == NifmInternetConnectionStatus_Connected ? 1 : 0;
    bool wireless = true;
    if (R_SUCCEEDED(nifmIsWirelessCommunicationEnabled(&wireless)) && !wireless)
        return 0;  // Airplane mode
    return -1;
#else
    return -1;
#endif
}

static void offlineText(char *error, size_t size)
{
    snprintf(error, size, "The console isn't connected to the internet. Turn off airplane mode, or connect to "
                          "Wi-Fi in System Settings, then try again");
}

typedef struct {
    NetResponse *out;
    size_t max;
    bool too_big, no_memory;
} OwnText;

static bool ownText(const void *data, size_t n, void *user)
{
    OwnText *t = user;
    if (t->out->size + n > t->max) {
        t->too_big = true;
        return false;
    }
    char *grown = realloc(t->out->data, t->out->size + n + 1);
    if (!grown) {
        t->no_memory = true;
        return false;
    }
    memcpy(grown + t->out->size, data, n);
    t->out->size += n;
    grown[t->out->size] = '\0';
    t->out->data = grown;
    return true;
}

static bool ownFetchText(NetClient *c, const char *url, const char *headers, const char *post_json, size_t max_bytes,
                         NetResponse *out)
{
    netResponseFree(out);
    out->status = 0;
    out->error[0] = '\0';
    OwnText t = {out, max_bytes, false, false};
    bool ok = tlsRequest(url, NET_USER_AGENT, headers, post_json, ownText, &t, NULL, NULL, c->cancel, &out->status,
                         out->error, sizeof(out->error));
    if (t.too_big)
        snprintf(out->error, sizeof(out->error), "The answer is too large");
    if (ok && !out->data) {
        out->data = calloc(1, 1);
        ok = out->data != NULL;
    }
    if (!ok)
        netResponseFree(out);
    return ok;
}

// ---------------------------------------------------------------- requests

static bool curlFetchText(NetClient *c, const char *url, const char *post_json, const char *extra, size_t max_bytes,
                          NetResponse *out, CURLcode *code)
{
    char curl_error[CURL_ERROR_SIZE] = "";
    commonOptions(c->curl, url, curl_error);
    TextSink sink = {out, max_bytes, false};
    struct curl_slist *headers = curl_slist_append(NULL, "Accept: application/json");
    if (post_json) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(c->curl, CURLOPT_POSTFIELDS, post_json);
        curl_easy_setopt(c->curl, CURLOPT_FOLLOWLOCATION, 0L);
    } else {
        curl_easy_setopt(c->curl, CURLOPT_HTTPGET, 1L);  // The handle is reused: never a POST left from before.
    }
    for (const char *h = extra; h && *h;) {
        const char *nl = strchr(h, '\n');
        size_t len = nl ? (size_t)(nl - h) : strlen(h);
        char line[512];
        if (len && len < sizeof(line)) {
            memcpy(line, h, len);
            line[len] = '\0';
            headers = curl_slist_append(headers, line);
        }
        h = nl ? nl + 1 : h + len;
    }
    curl_easy_setopt(c->curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c->curl, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c->curl, CURLOPT_WRITEFUNCTION, onText);
    curl_easy_setopt(c->curl, CURLOPT_WRITEDATA, &sink);
    if (c->cancel) {
        curl_easy_setopt(c->curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c->curl, CURLOPT_XFERINFOFUNCTION, onCancelCheck);
        curl_easy_setopt(c->curl, CURLOPT_XFERINFODATA, (void *)c->cancel);
    }
    CURLcode rc = curl_easy_perform(c->curl);
    *code = rc;
    curl_easy_getinfo(c->curl, CURLINFO_RESPONSE_CODE, &out->status);
    curl_slist_free_all(headers);
    bool ok = rc == CURLE_OK && out->status >= 200 && out->status < 300;
    if (rc == CURLE_ABORTED_BY_CALLBACK)
        snprintf(out->error, sizeof(out->error), "Cancelled");
    else if (sink.too_big)
        snprintf(out->error, sizeof(out->error), "The answer is too large");
    else if (rc != CURLE_OK)
        snprintf(out->error, sizeof(out->error), "%s", problemText(rc, curl_error));
    else if (!ok)
        snprintf(out->error, sizeof(out->error), "The server answered %ld", out->status);
    if (ok && !out->data) {
        out->data = calloc(1, 1);
        ok = out->data != NULL;
    }
    if (!ok)
        netResponseFree(out);
    return ok;
}

bool netFetchText(NetClient *c, const char *url, const char *post_json, size_t max_bytes, NetResponse *out)
{
    return netFetchTextEx(c, url, post_json, NULL, max_bytes, out);
}

bool netFetchTextEx(NetClient *c, const char *url, const char *post_json, const char *headers, size_t max_bytes,
                    NetResponse *out)
{
    memset(out, 0, sizeof(*out));
    bool own = strncasecmp(url, "https://", 8) == 0;
    if (own && g_own_first && ownFetchText(c, url, headers, post_json, max_bytes, out))
        return true;
    CURLcode rc = CURLE_OK;
    bool ok = curlFetchText(c, url, post_json, headers, max_bytes, out, &rc);
    if (!ok && own && !g_own_first && transportFailed(rc) && !(c->cancel && *c->cancel)) {
        char first[NET_ERROR_MAX];
        strCopy(first, sizeof(first), out->error);
        ok = ownFetchText(c, url, headers, post_json, max_bytes, out);
        if (ok) {
            g_own_first = true;
            logLine("net: the console's connection failed (%s); KaiMods' own works and is used from now on", first);
        }
    }
    if (!ok && rc != CURLE_ABORTED_BY_CALLBACK && strcmp(out->error, "Cancelled") != 0) {
        if (netOnline() == 0)
            offlineText(out->error, sizeof(out->error));
        logLine("net: %s: %s", url, out->error);  // A background request nobody waits for isn't logged.
    }
    return ok;
}

void netResponseFree(NetResponse *r)
{
    free(r->data);
    r->data = NULL;
    r->size = 0;
}

typedef struct {
    FILE *file;
    long long written, max;
    bool too_big, write_failed;
    NetProgress progress;
    void *user;
    bool cancelled;
    const volatile bool *cancel;
} FileSink;

static size_t onFile(char *data, size_t one, size_t count, void *user)
{
    FileSink *s = user;
    size_t n = one * count;
    if (s->max && s->written + (long long)n > s->max) {
        s->too_big = true;
        return 0;
    }
    if (fwrite(data, 1, n, s->file) != n) {
        s->write_failed = true;
        return 0;
    }
    s->written += (long long)n;
    return n;
}

static bool ownFile(const void *data, size_t n, void *user)
{
    return onFile((char *)data, 1, n, user) == n;
}

static int onProgress(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un)
{
    (void)ut, (void)un;
    FileSink *s = user;
    if ((s->cancel && *s->cancel) || (s->progress && !s->progress((long long)now, (long long)total, s->user))) {
        s->cancelled = true;
        return 1;
    }
    return 0;
}

static bool ownProgress(long long done, long long total, void *user)
{
    return onProgress(user, (curl_off_t)total, (curl_off_t)done, 0, 0) == 0;
}

// One try at a download into file (opened for writing): with KaiMods' own
// client or with curl. *rc gets curl's code (CURLE_COULDNT_CONNECT when the
// own client failed to connect).
static bool downloadOnce(NetClient *c, const char *url, FILE *file, bool with_own, FileSink *sink, CURLcode *rc,
                         char *error, size_t error_size)
{
    long status = 0;
    error[0] = '\0';
    if (with_own) {
        bool ok = tlsGet(url, NET_USER_AGENT, ownFile, sink, ownProgress, sink, c->cancel, &status, error,
                         error_size);
        *rc = ok ? CURLE_OK : CURLE_COULDNT_CONNECT;
        return ok;
    }
    char curl_error[CURL_ERROR_SIZE] = "";
    commonOptions(c->curl, url, curl_error);
    curl_easy_setopt(c->curl, CURLOPT_WRITEFUNCTION, onFile);
    curl_easy_setopt(c->curl, CURLOPT_WRITEDATA, sink);
    curl_easy_setopt(c->curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c->curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(c->curl, CURLOPT_XFERINFODATA, sink);
    curl_easy_setopt(c->curl, CURLOPT_ACCEPT_ENCODING, NULL);  // The file as it is.
    *rc = curl_easy_perform(c->curl);
    curl_easy_getinfo(c->curl, CURLINFO_RESPONSE_CODE, &status);
    (void)file;
    if (*rc != CURLE_OK) {
        snprintf(error, error_size, "%s", problemText(*rc, curl_error));
        return false;
    }
    if (status < 200 || status >= 300) {
        snprintf(error, error_size, "The server answered %ld", status);
        return false;
    }
    return true;
}

bool netDownload(NetClient *c, const char *url, const char *path, long long max_bytes, NetProgress progress,
                 void *user, char *error, size_t error_size)
{
    char part[KM_PATH_MAX];
    snprintf(part, sizeof(part), "%s.part", path);
    if (!mkdirsFor(part)) {
        snprintf(error, error_size, "Can't create the download folder");
        return false;
    }
    bool own = strncasecmp(url, "https://", 8) == 0;
    bool with_own = own && g_own_first;
    FileSink sink;
    memset(&sink, 0, sizeof(sink));
    CURLcode rc = CURLE_OK;
    bool ok = false, closed = true, used_own = false;
    for (int attempt = 0; attempt < 2; attempt++) {
        FILE *file = fopen(part, "wb");
        if (!file) {
            snprintf(error, error_size, "Can't create %s", pathName(part));
            return false;
        }
        sink = (FileSink){file, 0, max_bytes, false, false, progress, user, false, c->cancel};
        used_own |= with_own;
        ok = downloadOnce(c, url, file, with_own, &sink, &rc, error, error_size);
        closed = fclose(file) == 0;
        ok = ok && closed;
        if (ok || !own || sink.cancelled || sink.too_big || sink.write_failed || !closed)
            break;
        // The other client, once: KaiMods' own after curl couldn't connect, or curl after KaiMods' own failed.
        if (!with_own && !transportFailed(rc))
            break;
        with_own = !with_own;
    }
    if (ok && used_own && !g_own_first && rc == CURLE_OK) {
        g_own_first = true;
        logLine("net: the console's connection failed; KaiMods' own works and is used from now on");
    }
    if (!ok) {
        if (sink.cancelled)
            snprintf(error, error_size, "Cancelled");
        else if (sink.too_big)
            snprintf(error, error_size, "The file is larger than expected");
        else if (sink.write_failed || !closed)
            snprintf(error, error_size, "Writing to the SD card failed (is it full?)");
        else if (netOnline() == 0)
            offlineText(error, error_size);
        else if (!error[0])
            snprintf(error, error_size, "The download failed");
    }
    if (ok) {
        remove(path);
        ok = rename(part, path) == 0;
        if (!ok)
            snprintf(error, error_size, "Can't save %s", pathName(path));
    }
    if (!ok)
        remove(part);
    logLine("net: download %s -> %s: %s (%lld bytes%s)", url, pathName(path), ok ? "ok" : error, sink.written,
            used_own ? ", KaiMods' own connection" : "");
    return ok;
}

void netAddress(char *out, size_t size)
{
    out[0] = '\0';
#ifdef __SWITCH__
    struct in_addr ip = {.s_addr = (in_addr_t)gethostid()};
    // No network: 0, or the loopback address (seen in either byte order).
    if (ip.s_addr && ip.s_addr != htonl(INADDR_LOOPBACK) && ip.s_addr != INADDR_LOOPBACK)
        snprintf(out, size, "%s", inet_ntoa(ip));
#else
    snprintf(out, size, "127.0.0.1");
#endif
}
