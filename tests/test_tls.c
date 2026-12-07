// KaiMods' own HTTPS client: the pieces that need no network.
#include <string.h>

#include "check.h"
#include "tls.h"

void testTls(void)
{
    char host[256], path[1024];
    int port = 0;
    CHECK(tlsParseUrl("https://gamebanana.com/apiv11/Mod/443760/ProfilePage", host, sizeof(host), &port, path,
                      sizeof(path)));
    CHECK_STR(host, "gamebanana.com");
    CHECK_STR(path, "/apiv11/Mod/443760/ProfilePage");
    CHECK(port == 443);
    CHECK(tlsParseUrl("https://Files.GameBanana.com:8443", host, sizeof(host), &port, path, sizeof(path)));
    CHECK_STR(host, "Files.GameBanana.com");
    CHECK_STR(path, "/");
    CHECK(port == 8443);
    CHECK(tlsParseUrl("https://a.b?x=1&y=%20#frag", host, sizeof(host), &port, path, sizeof(path)));
    CHECK_STR(path, "/?x=1&y=%20");
    CHECK(!tlsParseUrl("http://gamebanana.com/", host, sizeof(host), &port, path, sizeof(path)));
    CHECK(!tlsParseUrl("https://user@evil.com/", host, sizeof(host), &port, path, sizeof(path)));
    CHECK(!tlsParseUrl("https://a.com:99999/", host, sizeof(host), &port, path, sizeof(path)));
    CHECK(!tlsParseUrl("https:///nohost", host, sizeof(host), &port, path, sizeof(path)));
    CHECK(!tlsParseUrl("https://a.com/with space", host, sizeof(host), &port, path, sizeof(path)));

    char body[] = "5\r\nhello\r\n7;ext=1\r\n, world\r\n0\r\nTrailer: x\r\n\r\n";
    long n = tlsDechunk(body, strlen(body));
    CHECK(n == 12 && !memcmp(body, "hello, world", 12));
    char bad[] = "5\r\nhel\r\n0\r\n\r\n";
    CHECK(tlsDechunk(bad, strlen(bad)) == -1);
    char nosize[] = "zz\r\n";
    CHECK(tlsDechunk(nosize, strlen(nosize)) == -1);
}
