// The phone page's server (phone.c), over real sockets on 127.0.0.1, and the
// QR code its address is shown as (qr.c; tools/qrcheck reads codes back
// with a real QR reader).
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "check.h"
#include "phone.h"
#include "qr.h"
#include "util.h"

#define PROOT "/tmp/kmtest-phone"

static void putFile(const char *path, const void *data, size_t size)
{
    mkdirsFor(path);
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(data, 1, size, f);
        fclose(f);
    }
}

// One request to the server; the whole answer (headers, then body) in out.
// Returns the status code, or -1 if it couldn't connect.
static int request(int port, const char *head, const void *body, size_t body_len, char *out, size_t size)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
        if (fd >= 0)
            close(fd);
        return -1;
    }
    send(fd, head, strlen(head), 0);
    const char *p = body;
    while (body_len) {
        ssize_t n = send(fd, p, body_len, 0);
        if (n <= 0)
            break;
        p += n;
        body_len -= (size_t)n;
    }
    shutdown(fd, SHUT_WR);  // All sent: a body shorter than it said ends here.
    size_t n = 0;
    ssize_t r;
    while (n + 1 < size && (r = recv(fd, out + n, size - 1 - n, 0)) > 0)
        n += (size_t)r;
    out[n] = '\0';
    close(fd);
    int code = 0;
    sscanf(out, "HTTP/1.1 %d", &code);
    return code;
}

static const char *bodyOf(const char *answer)
{
    const char *b = strstr(answer, "\r\n\r\n");
    return b ? b + 4 : "";
}

static int get(int port, const char *key, const char *path, char *out, size_t size)
{
    char head[600];
    snprintf(head, sizeof(head), "GET /k/%s/%s HTTP/1.1\r\nHost: x\r\n\r\n", key, path);
    return request(port, head, NULL, 0, out, size);
}

static int upload(int port, const char *key, const char *name_enc, const void *body, size_t len, long long said,
                  char *out, size_t size)
{
    char head[600];
    snprintf(head, sizeof(head), "POST /k/%s/upload?name=%s HTTP/1.1\r\nHost: x\r\nContent-Length: %lld\r\n\r\n", key,
             name_enc, said);
    return request(port, head, body, len, out, size);
}

static bool same(const char *path, const void *data, size_t size)
{
    size_t n = 0;
    char *got = fileRead(path, 1 << 24, &n);
    bool ok = got && n == size && !memcmp(got, data, size);
    free(got);
    return ok;
}

static void testPure(void)
{
    char out[256];
    CHECK(phoneUrlDecode("a%20b%2Fc+d", out, sizeof(out)) && !strcmp(out, "a b/c+d"));
    CHECK(!phoneUrlDecode("bad%zz", out, sizeof(out)));
    CHECK(!phoneUrlDecode("cut%2", out, sizeof(out)));
    CHECK(!phoneUrlDecode("nul%00.zip", out, sizeof(out)));
    CHECK(!phoneUrlDecode("toolong", out, 4));
    phoneSafeName("../../etc/passwd", out, sizeof(out));
    CHECK_STR(out, "passwd");
    phoneSafeName("C:\\Users\\me\\Cool Mod.zip", out, sizeof(out));
    CHECK_STR(out, "Cool Mod.zip");
    phoneSafeName("a:b*c?<d>|e\".7z", out, sizeof(out));
    CHECK_STR(out, "a_b_c__d__e_.7z");
    phoneSafeName("..hidden.zip", out, sizeof(out));
    CHECK_STR(out, "hidden.zip");
    phoneSafeName("name. ", out, sizeof(out));
    CHECK_STR(out, "name");
    phoneSafeName("....", out, sizeof(out));
    CHECK_STR(out, "file");
    phoneSafeName("", out, sizeof(out));
    CHECK_STR(out, "file");
    phoneSafeName("tab\there\n.zip", out, sizeof(out));
    CHECK_STR(out, "tab_here_.zip");
    char longer[300];
    memset(longer, 'a', 119);
    strcpy(longer + 119, "\xC3\xA9xyz.zip");  // An é cut in half at 120 bytes: it goes whole.
    phoneSafeName(longer, out, sizeof(out));
    CHECK(strlen(out) == 119 && out[118] == 'a');
    strcpy(longer + 118, "\xC3\xA9xyz.zip");  // Whole at the cut: it stays.
    phoneSafeName(longer, out, sizeof(out));
    CHECK(strlen(out) == 120 && !strcmp(out + 118, "\xC3\xA9"));
    strcpy(longer + 117, "\xE2\x82\xAC.zip");  // A 3-byte one (the euro sign), whole at the cut.
    phoneSafeName(longer, out, sizeof(out));
    CHECK(strlen(out) == 120 && !strcmp(out + 117, "\xE2\x82\xAC"));
    strcpy(longer + 118, "\xE2\x82\xAC.zip");  // The same, cut after two of its three bytes.
    phoneSafeName(longer, out, sizeof(out));
    CHECK(strlen(out) == 118);
    CHECK(phoneAlbumPath("2026/12/06/2026120610150000-AB.jpg"));
    CHECK(phoneAlbumPath("x.MP4") && phoneAlbumPath("x.png") && phoneAlbumPath("x.jpeg") && phoneAlbumPath("..x.jpg"));
    CHECK(!phoneAlbumPath("../x.jpg") && !phoneAlbumPath("a/../x.jpg") && !phoneAlbumPath("a/.."));
    CHECK(!phoneAlbumPath("/x.jpg") && !phoneAlbumPath("x.txt") && !phoneAlbumPath("a\\x.jpg"));
    CHECK(!phoneAlbumPath("sdmc:/x.jpg") && !phoneAlbumPath(""));
    // The code typed at the short address.
    char code[PHONE_CODE_LEN + 1];
    CHECK(phoneCodeParse("code=123456", code, sizeof(code)));
    CHECK_STR(code, "123456");
    CHECK(phoneCodeParse("x=1&code=123+456&y=2", code, sizeof(code)) && !strcmp(code, "123456"));
    CHECK(phoneCodeParse("code=123%20456", code, sizeof(code)) && !strcmp(code, "123456"));
    CHECK(phoneCodeParse("code=12-34-56", code, sizeof(code)) && !strcmp(code, "123456"));
    CHECK(phoneCodeParse("code=000042", code, sizeof(code)) && !strcmp(code, "000042"));
    CHECK(!phoneCodeParse("code=12345", code, sizeof(code)));     // Too few digits.
    CHECK(!phoneCodeParse("code=1234567", code, sizeof(code)));   // Too many.
    CHECK(!phoneCodeParse("code=12345a", code, sizeof(code)));    // Not a digit.
    CHECK(!phoneCodeParse("xcode=123456", code, sizeof(code)));   // Another name.
    CHECK(!phoneCodeParse("", code, sizeof(code)) && !phoneCodeParse(NULL, code, sizeof(code)));
    CHECK(!phoneCodeParse("code=123456", code, 4));              // No room.
    CHECK(!phoneCodeParse("code=12%zz3456", code, sizeof(code))); // Broken %XX.
}

static void testQr(void)
{
    static uint8_t m[QR_SIZE_MAX * QR_SIZE_MAX];
    int size = qrEncode("http://192.168.1.20:8090/k/5f0c2a9be1d47a38c6e2/", m);
    CHECK(size == 33);  // Version 4.
    if (size == 33) {
        // The finder in the top left: a dark ring, light inside it, the dark middle, a light edge.
        CHECK(m[0] && m[6] && !m[7] && m[1 * 33] && !m[1 * 33 + 1] && m[3 * 33 + 3] && !m[7 * 33 + 7]);
        CHECK(m[(33 - 1) * 33] && m[32] && !m[(33 - 8) * 33 + 7]);  // The other two finders' corners.
        CHECK(m[(33 - 8) * 33 + 8]);                              // The dark module.
        CHECK(m[6 * 33 + 8] && !m[6 * 33 + 9] && m[8 * 33 + 6] && !m[9 * 33 + 6]);  // Timing.
        CHECK(m[26 * 33 + 26] && !m[25 * 33 + 26] && m[24 * 33 + 24]);            // The alignment pattern at 26.
    }
    CHECK(qrEncode("A", m) == 21);
    char many[300];
    memset(many, 'x', 299);
    many[299] = '\0';
    CHECK(qrEncode(many, m) == 0);  // Too long for version 10.
    many[213] = '\0';
    CHECK(qrEncode(many, m) == 57);
}

static void testServer(void)
{
    CHECK(system("rm -rf " PROOT " && mkdir -p " PROOT) == 0);
    putFile(PROOT "/album/2026/12/06/20261206101500-AAA.jpg", "JPEG-A", 6);
    putFile(PROOT "/album/2026/12/06/20261206111500-BBB.mp4", "MP4-B", 5);
    putFile(PROOT "/album/2026/12/06/notes.txt", "no", 2);
    putFile(PROOT "/album/2026/12/05/20261205090000-CCC.png", "PNG-C", 5);
    putFile(PROOT "/album/2026/12/04/20261204235900-DDD.jpg", "D", 1);
    putFile(PROOT "/album/2026/11/30/20261130120000-EEE.jpeg", "E", 1);
    putFile(PROOT "/album/2026/12/06/20261206120000-FFF.png", "F", 1);
    putFile(PROOT "/album/Extra/20261201000000-My Shot.jpg", "MY", 2);
    int port = 18090 + (int)(getpid() % 1000);
    static const char page[] = "<html>KaiMods page</html>";
    CHECK(phoneStart(port, page, sizeof(page) - 1) && phoneRunning());
    char key[64];
    phoneKey(key, sizeof(key));
    CHECK(strlen(key) == PHONE_KEY_LEN && strspn(key, "0123456789abcdef") == PHONE_KEY_LEN);
    PhonePlaces places;
    memset(&places, 0, sizeof(places));
    snprintf(places.downloads, sizeof(places.downloads), PROOT "/sd/Downloads");
    snprintf(places.albums[0], PHONE_PATH_MAX, PROOT "/album/");
    places.album_count = 1;
    phoneSetPlaces(&places);
    static char out[1 << 21];
    // Without the key, nothing but the short address's box for the code.
    CHECK(request(port, "GET / HTTP/1.1\r\n\r\n", NULL, 0, out, sizeof(out)) == 200);
    CHECK(strstr(bodyOf(out), "name=\"code\"") && strstr(bodyOf(out), "action=\"/go\"") && !strstr(out, key));
    CHECK(request(port, "GET /album HTTP/1.1\r\n\r\n", NULL, 0, out, sizeof(out)) == 404);
    CHECK(get(port, "00000000000000000000", "", out, sizeof(out)) == 404);
    CHECK(request(port, "GET /k/ HTTP/1.1\r\n\r\n", NULL, 0, out, sizeof(out)) == 404);
    char head[200];
    snprintf(head, sizeof(head), "GET /k/%s HTTP/1.1\r\n\r\n", key);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 302);
    char location[100];
    snprintf(location, sizeof(location), "Location: /k/%s/\r\n", key);
    CHECK(strstr(out, location) != NULL);
    snprintf(head, sizeof(head), "GET /k/%sX/ HTTP/1.1\r\n\r\n", key);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 404);  // The key and more is not the key.
    // The short address: the right code goes on to the page; wrong ones count,
    // and after PHONE_CODE_TRIES even the right one is refused.
    char code[16];
    phoneCode(code, sizeof(code));
    CHECK(strlen(code) == PHONE_CODE_LEN && strspn(code, "0123456789") == PHONE_CODE_LEN);
    char wrong[PHONE_CODE_LEN + 1];
    snprintf(wrong, sizeof(wrong), "%06d", (atoi(code) + 1) % 1000000);
    snprintf(head, sizeof(head), "GET /go?code=%.3s+%s HTTP/1.1\r\n\r\n", code, code + 3);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 302 && strstr(out, location));
    snprintf(head, sizeof(head), "GET /go?code=%s HTTP/1.1\r\n\r\n", wrong);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 403 && strstr(bodyOf(out), "isn't the code") &&
          !strstr(out, key));
    CHECK(request(port, "GET /go?code=abc HTTP/1.1\r\n\r\n", NULL, 0, out, sizeof(out)) == 403);
    PhoneStatus st;
    phoneStatus(&st);
    CHECK(st.code_misses == 2);
    for (int i = 2; i < PHONE_CODE_TRIES; i++)
        CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 403);
    phoneStatus(&st);
    CHECK(st.code_misses == PHONE_CODE_TRIES);
    snprintf(head, sizeof(head), "GET /go?code=%s HTTP/1.1\r\n\r\n", code);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 403 && strstr(bodyOf(out), "Too many wrong codes") &&
          !strstr(out, key));
    phoneStatus(&st);
    CHECK(st.code_misses == PHONE_CODE_TRIES);  // Counting stops there.
    // The keyed address still works (the phone's QR code).
    // The page, what it shows, the Album.
    CHECK(get(port, key, "", out, sizeof(out)) == 200);
    CHECK_STR(bodyOf(out), page);
    CHECK(strstr(out, "Referrer-Policy: no-referrer") && strstr(out, "Content-Type: text/html"));
    CHECK(get(port, key, "state", out, sizeof(out)) == 200 && strstr(bodyOf(out), "\"link\":\"\""));
    phoneSetLink("https://www.nexusmods.com/game/mods/7", "A \"quoted\" mod");
    CHECK(get(port, key, "state", out, sizeof(out)) == 200);
    CHECK(strstr(bodyOf(out), "\"link\":\"https://www.nexusmods.com/game/mods/7\"") &&
          strstr(bodyOf(out), "A \\\"quoted\\\" mod"));
    CHECK(get(port, key, "album", out, sizeof(out)) == 200);
    // Newest first across the folders, each with its own name, time and kind; not the text file.
    CHECK_STR(bodyOf(out),
              "{\"total\":7,\"items\":["
              "{\"u\":\"a/0/2026/12/06/20261206120000-FFF.png\",\"n\":\"20261206120000-FFF.png\",\"w\":\"2026-12-06 12:00\",\"v\":0},"
              "{\"u\":\"a/0/2026/12/06/20261206111500-BBB.mp4\",\"n\":\"20261206111500-BBB.mp4\",\"w\":\"2026-12-06 11:15\",\"v\":1},"
              "{\"u\":\"a/0/2026/12/06/20261206101500-AAA.jpg\",\"n\":\"20261206101500-AAA.jpg\",\"w\":\"2026-12-06 10:15\",\"v\":0},"
              "{\"u\":\"a/0/2026/12/05/20261205090000-CCC.png\",\"n\":\"20261205090000-CCC.png\",\"w\":\"2026-12-05 09:00\",\"v\":0},"
              "{\"u\":\"a/0/2026/12/04/20261204235900-DDD.jpg\",\"n\":\"20261204235900-DDD.jpg\",\"w\":\"2026-12-04 23:59\",\"v\":0},"
              "{\"u\":\"a/0/Extra/20261201000000-My%20Shot.jpg\",\"n\":\"20261201000000-My Shot.jpg\",\"w\":\"2026-12-01 00:00\",\"v\":0},"
              "{\"u\":\"a/0/2026/11/30/20261130120000-EEE.jpeg\",\"n\":\"20261130120000-EEE.jpeg\",\"w\":\"2026-11-30 12:00\",\"v\":0}"
              "]}");
    CHECK(get(port, key, "a/0/Extra/20261201000000-My%20Shot.jpg", out, sizeof(out)) == 200);
    CHECK_STR(bodyOf(out), "MY");
    CHECK(strstr(out, "filename=\"20261201000000-My_Shot.jpg\""));
    CHECK(get(port, key, "a/0/2026/12/06/20261206101500-AAA.jpg", out, sizeof(out)) == 200);
    CHECK_STR(bodyOf(out), "JPEG-A");
    CHECK(strstr(out, "Content-Type: image/jpeg") && strstr(out, "inline"));
    CHECK(get(port, key, "a/0/2026/12/06/20261206101500-AAA.jpg?dl=1", out, sizeof(out)) == 200);
    CHECK(strstr(out, "attachment; filename=\"20261206101500-AAA.jpg\""));
    CHECK(get(port, key, "a/0/2026%2F12%2F05%2F20261205090000-CCC.png", out, sizeof(out)) == 200);
    CHECK(get(port, key, "a/0/..%2F..%2Fetc%2Fpasswd.jpg", out, sizeof(out)) == 404);
    CHECK(get(port, key, "a/0/../album/2026/12/06/20261206101500-AAA.jpg", out, sizeof(out)) == 404);
    CHECK(get(port, key, "a/0/2026/12/06/notes.txt", out, sizeof(out)) == 404);
    CHECK(get(port, key, "a/1/x.jpg", out, sizeof(out)) == 404 && get(port, key, "a/-1/x.jpg", out, sizeof(out)) == 404);
    CHECK(get(port, key, "nothing", out, sizeof(out)) == 404);
    // A file sent: into Downloads (made), under a safe name; the next of that name beside it.
    CHECK(upload(port, key, "..%2Fevil%3A1.zip", "hello world", 11, 11, out, sizeof(out)) == 200);
    CHECK(strstr(bodyOf(out), "\"ok\":true,\"name\":\"evil_1.zip\""));
    CHECK(same(PROOT "/sd/Downloads/evil_1.zip", "hello world", 11));
    CHECK(!fileExists(PROOT "/sd/Downloads/evil_1.zip.kmpart") && !fileExists(PROOT "/sd/evil_1.zip"));
    phoneStatus(&st);
    CHECK(st.stored == 1 && strEndsWithCase(st.stored_path, "/sd/Downloads/evil_1.zip") && !st.verb[0]);
    CHECK(st.asked >= 10);
    CHECK(upload(port, key, "evil%3A1.zip", "again", 5, 5, out, sizeof(out)) == 200);
    CHECK(strstr(bodyOf(out), "\"name\":\"evil_1 (2).zip\"") && same(PROOT "/sd/Downloads/evil_1 (2).zip", "again", 5));
    // A bigger one, in many pieces.
    size_t big = 3u << 20;
    char *data = malloc(big);
    for (size_t i = 0; data && i < big; i++)
        data[i] = (char)(i * 7 + (i >> 9));
    CHECK(data && upload(port, key, "Big%20Mod%20v2.7z", data, big, (long long)big, out, sizeof(out)) == 200);
    CHECK(data && same(PROOT "/sd/Downloads/Big Mod v2.7z", data, big));
    free(data);
    phoneStatus(&st);
    CHECK(st.stored == 3 && strEndsWithCase(st.stored_path, "/Big Mod v2.7z"));
    // Cut short: nothing is left, and it isn't counted.
    CHECK(upload(port, key, "cut.zip", "12345", 5, 100, out, sizeof(out)) == 200);
    CHECK(strstr(bodyOf(out), "\"ok\":false"));
    CHECK(!fileExists(PROOT "/sd/Downloads/cut.zip") && !fileExists(PROOT "/sd/Downloads/cut.zip.kmpart"));
    phoneStatus(&st);
    CHECK(st.stored == 3);
    // No length, no name, the wrong method.
    snprintf(head, sizeof(head), "POST /k/%s/upload?name=x.zip HTTP/1.1\r\n\r\n", key);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 411);
    CHECK(upload(port, key, "", "x", 1, 1, out, sizeof(out)) == 200 && strstr(bodyOf(out), "\"ok\":false"));
    CHECK(get(port, key, "upload", out, sizeof(out)) == 405);
    // Stopped: nothing answers. Started again: a new key.
    phoneStop();
    CHECK(!phoneRunning());
    CHECK(get(port, key, "", out, sizeof(out)) == -1);
    CHECK(phoneStart(port, page, sizeof(page) - 1));
    char key2[64];
    phoneKey(key2, sizeof(key2));
    CHECK(strlen(key2) == PHONE_KEY_LEN && strcmp(key, key2) != 0);
    CHECK(get(port, key, "", out, sizeof(out)) == 404 && get(port, key2, "", out, sizeof(out)) == 200);
    // A new code with it, taken again (the wrong ones were the old key's).
    phoneStatus(&st);
    CHECK(st.code_misses == 0);
    phoneCode(code, sizeof(code));
    snprintf(head, sizeof(head), "GET /go?code=%s HTTP/1.1\r\n\r\n", code);
    snprintf(location, sizeof(location), "Location: /k/%s/\r\n", key2);
    CHECK(request(port, head, NULL, 0, out, sizeof(out)) == 302 && strstr(out, location));
    phoneStop();
    phoneCode(code, sizeof(code));
    CHECK(!code[0]);
    // A kept key (phoneUseKey): the same address after a restart; a bad one: a new key.
    phoneUseKey(key2);
    CHECK(phoneStart(port, page, sizeof(page) - 1));
    char key3[64];
    phoneKey(key3, sizeof(key3));
    CHECK(!strcmp(key3, key2) && get(port, key2, "", out, sizeof(out)) == 200);
    // The network came back (phoneRelisten): a new listening socket on the same
    // port, with the same key and code, still answering.
    char code_before[16], code_after[16];
    phoneCode(code_before, sizeof(code_before));
    int listens = phoneListens();
    phoneRelisten();
    for (int i = 0; i < 150 && phoneListens() == listens; i++)
        usleep(20000);
    CHECK(phoneListens() == listens + 1);
    phoneKey(key3, sizeof(key3));
    phoneCode(code_after, sizeof(code_after));
    CHECK(!strcmp(key3, key2) && !strcmp(code_after, code_before));
    CHECK(get(port, key2, "", out, sizeof(out)) == 200);
    phoneStop();
    phoneRelisten();  // Stopped: nothing to do.
    usleep(100000);
    CHECK(phoneListens() == listens + 1);
    phoneUseKey("not-a-key");
    CHECK(phoneStart(port, page, sizeof(page) - 1));
    phoneKey(key3, sizeof(key3));
    CHECK(strlen(key3) == PHONE_KEY_LEN && strcmp(key3, key2) != 0);
    phoneStop();
    phoneUseKey("");
}

void testPhone(void)
{
    testPure();
    testQr();
    testServer();
}
