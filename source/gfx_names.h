// On the console (KAIMODS_GPU) both drawing backends are built: gfx.c and
// gfx_switch.c as cpu_gfx..., gfx_gl.c and gfx_gl_switch.c as gl_gfx...
// Each of those files defines GFX_AS_CPU or GFX_AS_GL before its includes,
// and gfx_both.c gives the rest of KaiMods the gfx.h names, going to the
// GPU or, if it didn't start, the CPU. Elsewhere (the PC tests, the GPU
// check) the names stay as they are.
#pragma once

#if defined(KAIMODS_GPU) && defined(GFX_AS_CPU)
#define GFX_RENAME(name) cpu_##name
#elif defined(KAIMODS_GPU) && defined(GFX_AS_GL)
#define GFX_RENAME(name) gl_##name
#endif

#ifdef GFX_RENAME
#define gfxInit GFX_RENAME(gfxInit)
#define gfxExit GFX_RENAME(gfxExit)
#define gfxBegin GFX_RENAME(gfxBegin)
#define gfxEnd GFX_RENAME(gfxEnd)
#define gfxSetTarget GFX_RENAME(gfxSetTarget)
#define gfxClear GFX_RENAME(gfxClear)
#define gfxFillRect GFX_RENAME(gfxFillRect)
#define gfxBlendRect GFX_RENAME(gfxBlendRect)
#define gfxFillRoundRect GFX_RENAME(gfxFillRoundRect)
#define gfxBlendRoundRect GFX_RENAME(gfxBlendRoundRect)
#define gfxFillCircle GFX_RENAME(gfxFillCircle)
#define gfxGradientV GFX_RENAME(gfxGradientV)
#define gfxFillTriangleRight GFX_RENAME(gfxFillTriangleRight)
#define gfxFillTriangleLeft GFX_RENAME(gfxFillTriangleLeft)
#define gfxLine GFX_RENAME(gfxLine)
#define gfxArc GFX_RENAME(gfxArc)
#define gfxTriangle GFX_RENAME(gfxTriangle)
#define gfxBlit GFX_RENAME(gfxBlit)
#define gfxBlitRounded GFX_RENAME(gfxBlitRounded)
#define gfxBlitDisc GFX_RENAME(gfxBlitDisc)
#define gfxDrawImageFb GFX_RENAME(gfxDrawImageFb)
#define gfxCopyFrame GFX_RENAME(gfxCopyFrame)
#define gfxSaveFrame GFX_RENAME(gfxSaveFrame)
#define gfxSaveRectFb GFX_RENAME(gfxSaveRectFb)
#define gfxSetClip GFX_RENAME(gfxSetClip)
#define gfxSetClipRound GFX_RENAME(gfxSetClipRound)
#define gfxResetClip GFX_RENAME(gfxResetClip)
#define gfxCanReadBack GFX_RENAME(gfxCanReadBack)
#define gfxForgetMasks GFX_RENAME(gfxForgetMasks)
#define gfxImageChanged GFX_RENAME(gfxImageChanged)
#define gfxDetail GFX_RENAME(gfxDetail)
#define gfxBlendMaskScaled GFX_RENAME(gfxBlendMaskScaled)
#define gfxBlendMask GFX_RENAME(gfxBlendMask)
#define gfxSetOffset GFX_RENAME(gfxSetOffset)
#define gfxSetBounds GFX_RENAME(gfxSetBounds)
#define gfxResetBounds GFX_RENAME(gfxResetBounds)
#define gfxSnapTake GFX_RENAME(gfxSnapTake)
#define gfxSnapCopy GFX_RENAME(gfxSnapCopy)
#define gfxSnapHas GFX_RENAME(gfxSnapHas)
#define gfxSnapDrop GFX_RENAME(gfxSnapDrop)
#define gfxSnapDraw GFX_RENAME(gfxSnapDraw)
#endif
