// The phone page: a small web server on the home network, for a phone's
// browser (the console shows its address as a QR code). The phone sends mod
// files (they go to the SD card's Downloads folder, and KaiMods offers to
// install them), saves the Album's screenshots and videos, and gets a link to
// the Nexus Mods page open on the console (to download it there with a free
// account). Every address has a random key in it, made new each time the
// server starts: without it, nothing is served. Plain POSIX sockets and files,
// so it runs on the PC too (the tests).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define PHONE_PORT 8090
#define PHONE_KEY_LEN 20  // Hex digits of the key (80 bits).
#define PHONE_PATH_MAX 512
#define PHONE_ALBUMS_MAX 4

typedef struct {
    char downloads[PHONE_PATH_MAX];                 // Files from the phone go here (made if missing).
    char albums[PHONE_ALBUMS_MAX][PHONE_PATH_MAX];  // The Album's folders (only read).
    int album_count;
} PhonePlaces;

typedef struct {
    bool running;
    int clients;                      // Connections open now.
    char verb[16];                    // "Receiving" while a file comes in, else "".
    char file[128];
    long long done, total;
    unsigned stored;                  // Files received whole so far.
    char stored_path[PHONE_PATH_MAX];  // The last one.
    unsigned asked;                   // Requests with the right key (a phone found the page).
} PhoneStatus;

// Starts listening on port (every address), with a new key; page: the page's
// HTML (copied). False if it can't.
bool phoneStart(int port, const char *page, size_t page_size);
// Stops it, and every connection.
void phoneStop(void);
bool phoneRunning(void);
// The key in the address now ("" when stopped).
void phoneKey(char *out, size_t size);
void phoneSetPlaces(const PhonePlaces *places);
// The mod page the phone page offers to open ("" for none).
void phoneSetLink(const char *url, const char *title);
void phoneStatus(PhoneStatus *out);

// ---- pure parts, for the tests
// %XX decoded ('+' stays). False if it doesn't fit or a %XX is broken.
bool phoneUrlDecode(const char *in, char *out, size_t size);
// A name to save a sent file under: no folders, no characters file systems
// refuse, not hidden, at most 120 bytes; "file" if nothing is left.
void phoneSafeName(const char *in, char *out, size_t size);
// True for a path inside an Album folder that may be served: relative, no
// "..", a picture (.jpg, .jpeg, .png) or a video (.mp4).
bool phoneAlbumPath(const char *rel);
