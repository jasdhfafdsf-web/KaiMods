// On the console (KAIMODS_GPU) both drawing backends are built, under their
// own names (gfx_names.h). This gives the rest of KaiMods the gfx.h names:
// the GPU's, or the CPU's if the GPU doesn't start (it's logged).
#if defined(KAIMODS_GPU) && defined(__SWITCH__)

#include <switch.h>

#include "gfx.h"
#include "log.h"

// Every gfx.h function either backend draws with: V (returns nothing) or R,
// return type, name, parameters, arguments.
#define GFX_BOTH_API(X)                                                                                  \
    X(V, void, gfxSetTarget, (uint32_t * pixels, uint32_t stride), (pixels, stride))                      \
    X(V, void, gfxClear, (Color color), (color))                                                          \
    X(V, void, gfxFillRect, (int x, int y, int w, int h, Color color), (x, y, w, h, color))               \
    X(V, void, gfxBlendRect, (int x, int y, int w, int h, Color color, unsigned alpha),                   \
      (x, y, w, h, color, alpha))                                                                         \
    X(V, void, gfxFillRoundRect, (int x, int y, int w, int h, int radius, Color color),                   \
      (x, y, w, h, radius, color))                                                                        \
    X(V, void, gfxBlendRoundRect, (int x, int y, int w, int h, int radius, Color color, unsigned alpha),  \
      (x, y, w, h, radius, color, alpha))                                                                 \
    X(V, void, gfxFillCircle, (int cx, int cy, int radius, Color color), (cx, cy, radius, color))         \
    X(V, void, gfxGradientV, (int x, int y, int w, int h, Color top, Color bottom),                       \
      (x, y, w, h, top, bottom))                                                                          \
    X(V, void, gfxFillTriangleRight, (int x, int y, int w, int h, Color color), (x, y, w, h, color))      \
    X(V, void, gfxFillTriangleLeft, (int x, int y, int w, int h, Color color), (x, y, w, h, color))       \
    X(V, void, gfxLine, (float x0, float y0, float x1, float y1, float thickness, Color color),           \
      (x0, y0, x1, y1, thickness, color))                                                                 \
    X(V, void, gfxArc, (float cx, float cy, float radius, float thickness, float start, float end, Color color), \
      (cx, cy, radius, thickness, start, end, color))                                                     \
    X(V, void, gfxTriangle, (float x0, float y0, float x1, float y1, float x2, float y2, Color color),     \
      (x0, y0, x1, y1, x2, y2, color))                                                                    \
    X(V, void, gfxBlit, (int x, int y, int size, int image_size, const uint32_t *pixels),                 \
      (x, y, size, image_size, pixels))                                                                   \
    X(V, void, gfxBlitRounded, (int x, int y, int size, int image_size, const uint32_t *pixels, int radius), \
      (x, y, size, image_size, pixels, radius))                                                           \
    X(V, void, gfxBlitDisc,                                                                               \
      (float cx, float cy, float radius, float hole, int image_size, const uint32_t *pixels, float angle), \
      (cx, cy, radius, hole, image_size, pixels, angle))                                                  \
    X(V, void, gfxDrawImageFb, (int x, int y, int w, int h, const uint32_t *pixels), (x, y, w, h, pixels)) \
    X(V, void, gfxCopyFrame, (const uint32_t *pixels), (pixels))                                          \
    X(V, void, gfxSaveFrame, (uint32_t * pixels), (pixels))                                               \
    X(V, void, gfxSaveRectFb, (int x, int y, int w, int h, uint32_t *out), (x, y, w, h, out))             \
    X(V, void, gfxSetClip, (int x, int y, int w, int h), (x, y, w, h))                                    \
    X(V, void, gfxSetClipRound, (int x, int y, int w, int h, int radius), (x, y, w, h, radius))           \
    X(V, void, gfxResetClip, (void), ())                                                                  \
    X(R, bool, gfxCanReadBack, (void), ())                                                                \
    X(V, void, gfxForgetMasks, (void), ())                                                                \
    X(V, void, gfxImageChanged, (const uint32_t *pixels), (pixels))                                       \
    X(R, float, gfxDetail, (void), ())                                                                    \
    X(V, void, gfxBlendMaskScaled,                                                                        \
      (float x, float y, float w, float h, const uint8_t *mask, int mask_w, int mask_h, int stride, Color color), \
      (x, y, w, h, mask, mask_w, mask_h, stride, color))                                                  \
    X(V, void, gfxBlendMask, (int x, int y, int w, int h, const uint8_t *mask, int stride, Color color),  \
      (x, y, w, h, mask, stride, color))                                                                  \
    X(V, void, gfxSetOffset, (int dx), (dx))                                                              \
    X(V, void, gfxSetBounds, (int x, int y, int w, int h), (x, y, w, h))                                  \
    X(V, void, gfxResetBounds, (void), ())                                                                \
    X(R, bool, gfxSnapTake, (int slot), (slot))                                                           \
    X(V, void, gfxSnapCopy, (int to, int from), (to, from))                                               \
    X(R, bool, gfxSnapHas, (int slot), (slot))                                                            \
    X(V, void, gfxSnapDrop, (int slot), (slot))                                                           \
    X(V, void, gfxSnapDraw, (int slot, int dx, unsigned alpha), (slot, dx, alpha))                        \
    X(V, void, gfxExit, (void), ())                                                                       \
    X(V, void, gfxBegin, (void), ())                                                                      \
    X(V, void, gfxEnd, (void), ())

#define DECLARE(kind, ret, name, params, args)                                                           \
    ret cpu_##name params;                                                                                \
    ret gl_##name params;
GFX_BOTH_API(DECLARE)
bool cpu_gfxInit(void);
bool gl_gfxInit(void);

static bool g_gpu;

bool gfxOnGpu(void)
{
    return g_gpu;
}

#define FORWARD_V(ret, name, params, args)                                                               \
    ret name params                                                                                       \
    {                                                                                                     \
        if (g_gpu)                                                                                        \
            gl_##name args;                                                                               \
        else                                                                                              \
            cpu_##name args;                                                                              \
    }
#define FORWARD_R(ret, name, params, args)                                                               \
    ret name params                                                                                       \
    {                                                                                                     \
        return g_gpu ? gl_##name args : cpu_##name args;                                                  \
    }
#define FORWARD(kind, ret, name, params, args) FORWARD_##kind(ret, name, params, args)
GFX_BOTH_API(FORWARD)

bool gfxInit(void)
{
    if (gl_gfxInit()) {
        g_gpu = true;
        logLine("drawing: GPU (OpenGL ES)");
        return true;
    }
    // The GPU's window layer goes, so the framebuffer can have it.
    nwindowReleaseVi2Layer(nwindowGetDefault());
    g_gpu = false;
    bool ok = cpu_gfxInit();
    logLine("drawing: the GPU didn't start; the CPU %s", ok ? "draws instead" : "didn't start either");
    return ok;
}

#endif
