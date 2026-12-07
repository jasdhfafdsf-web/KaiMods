// KaiMods' own HTTPS client against the real servers (needs the internet):
// DNS asked directly, GameBanana's API, a download through a redirect, a
// picture, cancelling, and certificates that must be refused.
//   make tlslive
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"
#include "log.h"
#include "tls.h"
#include "util.h"

static int g_failed, g_checks;

#define EXPECT(cond, ...)                                                                                              \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_failed++;                                                                                                \
            printf("  FAILED: ");                                                                                      \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

typedef struct {
    char *data;
    size_t size;
} Buf;

static bool collect(const void *data, size_t n, void *user)
{
    Buf *b = user;
    char *grown = realloc(b->data, b->size + n + 1);
    if (!grown)
        return false;
    memcpy(grown + b->size, data, n);
    b->size += n;
    grown[b->size] = '\0';
    b->data = grown;
    return true;
}

static int g_progress_calls;
static bool progress(long long done, long long total, void *user)
{
    (void)done, (void)total, (void)user;
    g_progress_calls++;
    return true;
}

// Asks to stop after the first piece (the client must notice before reading more).
static bool cancelSoon(long long done, long long total, void *user)
{
    (void)done, (void)total;
    *(volatile bool *)user = true;
    return true;
}

static bool get(const char *url, Buf *b, long *status, char *error, size_t size)
{
    free(b->data);
    b->data = NULL;
    b->size = 0;
    return tlsGet(url, "KaiMods/test (kaiHEN mod manager)", collect, b, progress, NULL, NULL, status, error, size);
}

int main(void)
{
    logOpen();
    tlsSetCaPath("../romfs/cacert.pem");
    char error[200];
    long status = 0;
    Buf b = {0};

    unsigned char addr[4];
    EXPECT(tlsDnsQuery("1.1.1.1", "gamebanana.com", addr), "DNS at 1.1.1.1 found no address");
    printf("gamebanana.com via 1.1.1.1: %d.%d.%d.%d\n", addr[0], addr[1], addr[2], addr[3]);
    EXPECT(tlsDnsQuery("8.8.8.8", "files.gamebanana.com", addr), "DNS at 8.8.8.8 found no address");

    bool ok = get("https://gamebanana.com/apiv11/Mod/443760/ProfilePage", &b, &status, error, sizeof(error));
    printf("profile: %s, status %ld, %zu bytes %s\n", ok ? "ok" : "FAILED", status, b.size, error);
    EXPECT(ok && status == 200, "the profile didn't load: %s", error);
    static DbProfile p;
    EXPECT(ok && gbParseProfile(b.data, b.size, "1.0.0", &p) && p.mod.id == 443760, "the profile didn't parse");

    ok = get("https://gamebanana.com/apiv11/Mod/Index?_nPage=1&_nPerpage=20&_aFilters%5BGeneric_Game%5D=7617"
             "&_sSort=Generic_MostDownloaded",
             &b, &status, error, sizeof(error));
    static DbMod mods[40];
    int count = 0, total = 0;
    EXPECT(ok && gbParseList(b.data, b.size, mods, 40, &count, &total) && count == 20, "the list failed: %s", error);
    printf("list: %d of %d\n", count, total);

    g_progress_calls = 0;
    ok = get("https://gamebanana.com/dl/997373", &b, &status, error, sizeof(error));  // 302 to files.gamebanana.com
    printf("download: %s, %zu bytes, %d progress calls %s\n", ok ? "ok" : "FAILED", b.size, g_progress_calls, error);
    EXPECT(ok && b.size == 17303 && b.data[0] == 'P' && b.data[1] == 'K', "the download is wrong: %s", error);
    EXPECT(g_progress_calls > 0, "no progress");

    ok = get("https://images.gamebanana.com/img/ss/mods/220-90_6464b80185057.jpg", &b, &status, error, sizeof(error));
    EXPECT(ok && b.size > 1000 && (unsigned char)b.data[0] == 0xFF && (unsigned char)b.data[1] == 0xD8,
           "the picture failed: %s", error);
    printf("picture: %zu bytes\n", b.size);

    ok = get("https://gamebanana.com/apiv11/Mod/999999999/ProfilePage", &b, &status, error, sizeof(error));
    printf("missing mod: %s, status %ld: %s\n", ok ? "ok" : "refused", status, error);
    // GameBanana answers 404 or 200 with an error: either way the app's parser must refuse it.
    static DbProfile missing;
    EXPECT(!ok || (b.data && strstr(b.data, "_sErrorCode") && !gbParseProfile(b.data, b.size, "1.0.0", &missing)),
           "a missing mod's page was accepted");

    ok = get("https://expired.badssl.com/", &b, &status, error, sizeof(error));
    printf("expired certificate: %s: %s\n", ok ? "ACCEPTED" : "refused", error);
    EXPECT(!ok && strstr(error, "certificate"), "an expired certificate wasn't refused");
    ok = get("https://wrong.host.badssl.com/", &b, &status, error, sizeof(error));
    printf("wrong host name: %s: %s\n", ok ? "ACCEPTED" : "refused", error);
    EXPECT(!ok && strstr(error, "certificate"), "a certificate for another name wasn't refused");
    ok = get("https://self-signed.badssl.com/", &b, &status, error, sizeof(error));
    printf("self-signed: %s: %s\n", ok ? "ACCEPTED" : "refused", error);
    EXPECT(!ok && strstr(error, "certificate"), "a self-signed certificate wasn't refused");

    volatile bool cancel = true;
    ok = tlsGet("https://gamebanana.com/dl/997373", "KaiMods/test", collect, &b, NULL, NULL, &cancel, &status, error,
                sizeof(error));
    EXPECT(!ok && strstr(error, "Cancelled"), "cancelling before the start didn't stop it: %s", error);
    printf("cancelled before the start: %s\n", error);

    // Cancelled once the first bytes arrived (as when the player leaves the page).
    cancel = false;
    free(b.data);
    b.data = NULL;
    b.size = 0;
    ok = tlsGet("https://gamebanana.com/dl/997373", "KaiMods/test", collect, &b, cancelSoon, (void *)&cancel, &cancel,
                &status, error, sizeof(error));
    printf("cancelled during the transfer: %s after %zu bytes\n", error, b.size);
    EXPECT(!ok && strstr(error, "Cancelled") && b.size < 17303, "cancelling during the transfer didn't stop it: %s",
           error);

    free(b.data);
    for (int i = 0; i < logCount(); i++)
        printf("log: %s\n", logGet(i));
    logClose();
    printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
