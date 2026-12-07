#include "touch.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TOUCH_HITS_MAX 384
#define TOUCH_AREAS_MAX 16
#define TOUCH_SWIPE_PX 160           // px sideways for a swipe.
#define TOUCH_SWIPE_NS 500000000ull  // A swipe is quicker than this.
#define STILL_NS 100000000ull        // Held still this long before lifting: no glide.
#define GLIDE_START 300.0f           // px/s at the lift: slower, no glide.
#define GLIDE_MAX 6000.0f            // px/s: a glide starts no faster.
#define GLIDE_MIN 25.0f              // px/s: slower, the glide ends.
#define GLIDE_TAU 0.42f              // s: a glide slows by e in this long.
#define FRAME_MAX 0.1f               // s: a longer frame counts as this long.

typedef struct {
    int x, y, w, h, id;
} TouchArea;

static TouchHit s_hits[TOUCH_HITS_MAX];
static int s_hit_count;
static TouchArea s_areas[TOUCH_AREAS_MAX];
static int s_area_count;
static bool s_clip;
static int s_cx0, s_cy0, s_cx1, s_cy1;
static bool s_mute;

void touchMute(bool on)
{
    s_mute = on;
}

void touchClear(void)
{
    s_hit_count = 0;
    s_area_count = 0;
    s_clip = false;
}

void touchClip(int x, int y, int w, int h)
{
    s_clip = true;
    s_cx0 = x;
    s_cy0 = y;
    s_cx1 = x + w;
    s_cy1 = y + h;
}

void touchClipOff(void)
{
    s_clip = false;
}

void touchAdd(int x, int y, int w, int h, int *var, int value, uint64_t key)
{
    if (s_mute)
        return;
    if (s_clip) {
        int x0 = x > s_cx0 ? x : s_cx0, y0 = y > s_cy0 ? y : s_cy0;
        int x1 = x + w < s_cx1 ? x + w : s_cx1, y1 = y + h < s_cy1 ? y + h : s_cy1;
        x = x0, y = y0, w = x1 - x0, h = y1 - y0;
    }
    if (w <= 0 || h <= 0 || s_hit_count >= TOUCH_HITS_MAX)
        return;
    TouchHit *t = &s_hits[s_hit_count++];
    t->x = x;
    t->y = y;
    t->w = w;
    t->h = h;
    t->var = var;
    t->value = value;
    t->key = key;
}

void touchScrollArea(int x, int y, int w, int h, int id)
{
    if (s_mute || w <= 0 || h <= 0 || s_area_count >= TOUCH_AREAS_MAX)
        return;
    s_areas[s_area_count++] = (TouchArea){x, y, w, h, id};
}

static const TouchHit *hitAt(int x, int y)
{
    for (int i = s_hit_count - 1; i >= 0; i--) {
        const TouchHit *h = &s_hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return h;
    }
    return NULL;
}

static int areaAt(int x, int y)
{
    for (int i = s_area_count - 1; i >= 0; i--) {
        const TouchArea *a = &s_areas[i];
        if (x >= a->x && x < a->x + a->w && y >= a->y && y < a->y + a->h)
            return a->id;
    }
    return 0;
}

TouchEvents touchFrame(TouchState *t, bool down, int x, int y, uint64_t now_ns)
{
    TouchEvents ev;
    memset(&ev, 0, sizeof(ev));
    float dt = t->last_ns && now_ns > t->last_ns ? (float)(now_ns - t->last_ns) / 1e9f : 0.0f;
    if (dt > FRAME_MAX)
        dt = FRAME_MAX;
    t->last_ns = now_ns;
    float move = 0;  // px the content moves this frame.
    if (down && !t->down) {
        // The finger went down. On a gliding list it only stops the glide.
        t->stopper = t->glide != 0;
        t->down = true;
        t->sx = t->x = x;
        t->sy = t->y = y;
        t->t0 = t->moved_ns = now_ns;
        t->moved = false;
        t->axis = 0;
        t->speed = t->glide = t->carry = t->vx = 0;
        t->px0 = x;
        t->area = areaAt(x, y);
    } else if (down) {
        int dx = x - t->sx, dy = y - t->sy;
        if (!t->moved) {
            if (abs(dx) > TOUCH_SLOP || abs(dy) > TOUCH_SLOP) {
                // Too far for a tap: a drag from here on (the list doesn't jump
                // by the distance already moved).
                t->moved = true;
                t->axis = abs(dy) >= abs(dx) ? 1 : 2;
                t->moved_ns = now_ns;
                t->px0 = x;  // A pan moves the page from here on, without a jump.
                if (t->axis == 2) {
                    ev.pan = true;
                    ev.pan_sx = t->sx;
                    ev.pan_total = x - t->sx;
                }
            }
        } else if (t->axis == 1) {
            int step = y - t->y;
            move = (float)step;
            if (dt > 0)
                t->speed = t->speed * 0.4f + (float)step / dt * 0.6f;
            if (step)
                t->moved_ns = now_ns;
        } else if (t->axis == 2) {
            int step = x - t->x;
            if (dt > 0)
                t->vx = t->vx * 0.4f + (float)step / dt * 0.6f;
            if (step)
                t->moved_ns = now_ns;
            ev.pan = true;
            ev.pan_dx = x - t->px0;
            ev.pan_sx = t->sx;
            ev.pan_total = x - t->sx;
        }
        t->x = x;
        t->y = y;
    } else if (t->down) {
        // Lifted (x and y are not given then: where it was last counts).
        t->down = false;
        if (!t->moved) {
            const TouchHit *h = t->stopper ? NULL : hitAt(t->sx, t->sy);
            if (h) {
                ev.tap = true;
                ev.hit = *h;
            }
        } else if (t->axis == 2) {
            int dx = t->x - t->sx, dy = t->y - t->sy;
            if (now_ns - t->t0 < TOUCH_SWIPE_NS && abs(dx) >= TOUCH_SWIPE_PX && abs(dx) > 2 * abs(dy))
                ev.swipe = dx < 0 ? -1 : 1;
            ev.pan_end = true;
            ev.pan_dx = t->x - t->px0;
            ev.pan_sx = t->sx;
            ev.pan_total = t->x - t->sx;
            ev.pan_vx = now_ns - t->moved_ns < STILL_NS ? t->vx : 0.0f;
        } else if (!t->calm && t->area && now_ns - t->moved_ns < STILL_NS && fabsf(t->speed) >= GLIDE_START) {
            t->glide = t->speed > GLIDE_MAX ? GLIDE_MAX : t->speed < -GLIDE_MAX ? -GLIDE_MAX : t->speed;
        }
    } else if (t->glide != 0 && dt > 0) {
        // The glide goes on after the finger lifts, slower each frame.
        move = t->glide * dt;
        t->glide *= expf(-dt / GLIDE_TAU);
        if (fabsf(t->glide) < GLIDE_MIN)
            t->glide = 0;
    }
    if (move != 0 && t->area) {
        t->carry += move;
        int whole = (int)t->carry;
        t->carry -= (float)whole;
        if (whole) {
            ev.area = t->area;
            ev.scroll = whole;
        }
    }
    return ev;
}

bool touchActive(const TouchState *t)
{
    return t->down || t->glide != 0;
}

bool touchPressed(const TouchState *t, TouchHit *out)
{
    if (!t->down || t->moved || t->stopper)
        return false;
    const TouchHit *h = hitAt(t->sx, t->sy);
    if (h && out)
        *out = *h;
    return h != NULL;
}
