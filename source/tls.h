// HTTPS without the console's own TLS and DNS services: KaiMods' fallback
// when curl (which uses them) can't connect. Names are looked up with the
// system first, then by asking public DNS servers directly (UDP); TLS is
// mbedtls, checking the server's certificate against Mozilla's root
// certificates (romfs:/cacert.pem) and its name. Only GET, over HTTP/1.1,
// following redirects.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Where the root certificates are (PEM). Read once, on first use.
void tlsSetCaPath(const char *path);

// Gets the body piece by piece; false stops the transfer.
typedef bool (*TlsSink)(const void *data, size_t size, void *user);
// Bytes so far and the total (0 if the server didn't say); false cancels.
typedef bool (*TlsProgress)(long long done, long long total, void *user);

// GETs an https:// address. status gets the final HTTP status (0 if none).
// cancel (may be NULL) stops it when it becomes true. False with error on
// failure, including a non-2xx answer.
bool tlsGet(const char *url, const char *user_agent, TlsSink sink, void *user, TlsProgress progress, void *puser,
            const volatile bool *cancel, long *status, char *error, size_t error_size);

// The same with extra header lines ("Name: value\n" each, may be NULL) and,
// when body isn't NULL, a POST of that JSON.
bool tlsRequest(const char *url, const char *user_agent, const char *headers, const char *body, TlsSink sink,
                void *user, TlsProgress progress, void *puser, const volatile bool *cancel, long *status, char *error,
                size_t error_size);

// ---- pieces, for the tests
// Splits "https://host[:port]/path?query". False if it isn't https or too long.
bool tlsParseUrl(const char *url, char *host, size_t host_size, int *port, char *path, size_t path_size);
// An IPv4 address for host from a DNS server ("1.1.1.1"), asked over UDP.
bool tlsDnsQuery(const char *server, const char *host, unsigned char addr[4]);
// Decodes HTTP's chunked transfer coding in place: returns the decoded length,
// or -1 if it's malformed. Used on whole bodies only by the tests; the client
// decodes as it reads.
long tlsDechunk(char *data, size_t size);
