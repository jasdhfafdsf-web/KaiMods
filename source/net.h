// HTTP(S) with libcurl (on the console, curl uses the system's TLS service),
// based on KaiPlayer's net.c. A client keeps its connection between requests.
// One thread uses a client at a time.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define NET_USER_AGENT "KaiMods/" KAIMODS_VERSION " (kaiHEN mod manager)"
#define NET_ERROR_MAX 160

// Starts sockets and curl (counted: each netInit needs a netExit).
bool netInit(void);
void netExit(void);

typedef struct NetClient NetClient;
NetClient *netClientOpen(void);
void netClientClose(NetClient *c);
// A flag that, when it becomes true, stops the client's transfer in progress
// (it fails with "Cancelled"): for a background request nobody waits for any more.
void netClientSetCancel(NetClient *c, const volatile bool *cancel);

typedef struct {
    char *data;  // NUL-terminated; free with netResponseFree.
    size_t size;
    long status;
    char error[NET_ERROR_MAX];
} NetResponse;

// GET (post_json NULL) or POST a JSON body. True for a 2xx answer that fits in max_bytes.
bool netFetchText(NetClient *c, const char *url, const char *post_json, size_t max_bytes, NetResponse *out);
// The same with extra header lines ("Name: value\n" each; may be NULL).
// On failure out->status still says what the server answered (403...).
bool netFetchTextEx(NetClient *c, const char *url, const char *post_json, const char *headers, size_t max_bytes,
                    NetResponse *out);
void netResponseFree(NetResponse *r);

// Downloads to a file (written as path.part, renamed at the end). progress
// gets bytes so far and the total (0 if the server didn't say), and returns
// false to cancel. max_bytes limits the size (0: none).
typedef bool (*NetProgress)(long long done, long long total, void *user);
bool netDownload(NetClient *c, const char *url, const char *path, long long max_bytes, NetProgress progress,
                 void *user, char *error, size_t error_size);

// Whether the console is connected to the internet (the system's own idea):
// 1 yes, 0 no (offline or airplane mode), -1 can't tell.
int netOnline(void);

// The console's IPv4 address ("192.168.1.20"), "" without a network.
void netAddress(char *out, size_t size);
