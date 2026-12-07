// Touch, as on a phone: a tap presses what's under the finger, a drag scrolls
// the list under it (by the pixel, gliding on after a flick) and never taps,
// and a sideways drag moves the page (a pan: app.c follows it with the page,
// and a quick one is also a swipe). Platform-free. The drawing code records
// where things are (touchAdd, touchScrollArea); app.c turns a frame's touch
// into keys, scrolling and pages.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// A place on screen, and what a tap on it does: var (may be NULL) is set to
// value, and key is pressed (0: none).
typedef struct {
    int x, y, w, h;
    int *var;
    int value;
    uint64_t key;
} TouchHit;

// Forgets the places and scroll areas drawn last frame. Call before drawing.
void touchClear(void);
// Records a place drawn now. The last one recorded wins where places overlap.
// Inside touchClip, only the part inside the clip is recorded.
void touchAdd(int x, int y, int w, int h, int *var, int value, uint64_t key);
// Limits the places recorded after it to a rectangle (a scrolled list's own
// area: a row half under the heading isn't tapped through the heading).
void touchClip(int x, int y, int w, int h);
void touchClipOff(void);
// A part of the screen a drag scrolls; id (1 and up) tells the app which list.
void touchScrollArea(int x, int y, int w, int h, int id);
// While on, places and scroll areas aren't recorded: a page drawn while it
// slides (it isn't where it says), or one only shown beside the real one.
void touchMute(bool on);

// Movement (px) a finger may make and still tap. Beyond it, the touch is a drag.
#define TOUCH_SLOP 14

typedef struct {
    bool down;
    int sx, sy;          // Where the touch began.
    int x, y;            // Where it was last.
    uint64_t t0;         // When it began (ns).
    uint64_t last_ns;    // The last frame (ns).
    uint64_t moved_ns;   // When it last moved (ns).
    bool moved;          // It went too far to be a tap.
    bool stopper;        // It stopped a glide: it doesn't tap.
    int axis;            // Once moved: 1 up and down (a scroll), 2 sideways.
    int area;            // The scroll area it began on (0: none).
    float speed;         // px per second, finger down +.
    float glide;         // px per second the list still moves after a flick.
    float carry;         // Part of a px not yet scrolled.
    int px0;             // A pan: x where it began moving the page.
    float vx;            // A pan: px per second, right +.
    bool calm;           // Reduce motion: no glide after a flick.
} TouchState;

typedef struct {
    bool tap;    // A tap landed on a place: hit is it.
    TouchHit hit;
    int area;    // The scroll area scroll moves (0: none).
    int scroll;  // px the content moves this frame: + down (the finger went down), - up.
    int swipe;   // +1 right, -1 left: a quick sideways swipe.
    bool pan;    // A sideways drag is on: the page moves pan_dx px (right +).
    bool pan_end;  // It ended (the finger lifted) this frame, at pan_dx, moving pan_vx.
    int pan_dx;
    int pan_sx;    // Where the finger first touched (x): an edge, for going back.
    int pan_total; // px from there (right +): which way it set off.
    float pan_vx;  // px per second at the lift (0 if it was held still).
} TouchEvents;

// One frame. down: the finger is on the screen, at (x, y).
TouchEvents touchFrame(TouchState *t, bool down, int x, int y, uint64_t now_ns);
// True while the touch's state draws differently: a finger on a place (a
// pressed look), a drag, or a glide.
bool touchActive(const TouchState *t);
// The place a finger is pressing (down, not moved): false if none.
bool touchPressed(const TouchState *t, TouchHit *out);
