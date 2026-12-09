// FSR 3 upscaling (setting fsr3, Vulkan renderer only, experimental): the 3D picture is drawn
// smaller than the window texture, with the camera moved by a fraction of a pixel each frame,
// and AMD's FSR 3 (src/gfx/vulkan/vk_fsr3.cpp) builds the full-size picture from it and the
// frames before it. The HUD is then drawn over it at full size, as before.
//
//   fsr3  0 off, 1 quality (3D picture 1/1.5 the size each way), 2 balanced (1/1.7),
//         3 performance (1/2), 4 native (full size, FSR 3 only smooths the edges)
//
// The game already knows how to draw its 3D picture smaller: the Switch's variable resolution
// (CGameVariableResEnabled) draws it into the top-left part of its targets (rectViewport3D) and
// stretches that over the window texture with the upscale shader. sRenderScenes
// (X/Client/CGame.cpp, patched in cmake/DecompSources.cmake) calls D3ModFsr3Viewport to set
// that part's size, and D3ModFsr3Upscale once the game has stretched it, which draws FSR 3's
// picture over the stretched one. Between the two the main camera's projection carries the
// jitter (D3ModFsr3Projection, called where CameraManagerSetCurrentCamera loads it).
//
// The game keeps no per-object motion, so the motion vectors FSR needs come from the camera
// and the depth (see src/gfx/vulkan/fsr3/inputs.comp): the ground and walls are right; things
// that move on their own lean on the new frame instead. The game's FXAA is skipped while FSR 3
// is on, as FSR 3 smooths the edges itself.
#include "X/Client/CPlayer.h"
#include "X/Client/Camera/Camera.h"
#include "X/Client/Definitions/TextureDefinition.h"
#include "X/Client/Gfx/GfxAPI.h"
#include "X/Client/Gfx/NX64/NX64NVN.h"
#include "X/Client/RActors/RActors.h"
#include "X/Client/RWindow.h"
#include "X/Sigma/Math/Matrix.h"
#include "X/Sigma/Math/Rect.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>

const Camera & CameraManagerGetCamera(const int32 nCameraIndex);   // X/Client/Camera/CameraManager.cpp
void CameraManagerRestoreCurrentCameraToMainCamera();

// Shared with src/gfx/vulkan/nvn_vulkan.cpp (keep the two in step).
struct D3Fsr3Frame
{
    const void * color;         // NVN textures: the 3D picture (drawn at 0, 0) and its depth
    const void * depth;
    int renderWidth, renderHeight;
    float jitter[2];            // render pixels, x right and y down
    float reproject[16];        // column-major: this frame's unjittered clip position to the last frame's
    float nearPlane, farPlane, fovY, deltaMs;
    int reset;
    int hero;                   // the hero's part below is set
    float heroLocal[16];        // column-major: this frame's unjittered clip position to the hero's cylinder
                                // (x, y within 1 inside it, z 0 at the feet and 1 at the top)
    float heroFloor;            // the z above which a pixel inside counts as the hero, not the ground
    float heroMotion[2];        // the hero's move on screen since the last frame (last minus now, 0 to 1 units)
    int maxRenderWidth, maxRenderHeight;    // the largest renderWidth/Height can be (dynamic resolution shrinks them)
};
extern "C" __attribute__((weak)) int d3_fsr3_upscale(const D3Fsr3Frame * ptFrame);
// The renderer's mip bias for the 3D picture's textures (src/gfx/vulkan/nvn_vulkan.cpp), 0 for none.
extern "C" __attribute__((weak)) void d3_scene_lod_bias(float flBias);
extern "C" __attribute__((weak)) int d3_renderer_filters(void);

namespace {

const float kScales[] = {0.0f, 1.5f, 1.7f, 2.0f, 1.0f};

bool sgbActive;                 // between D3ModFsr3Viewport and D3ModFsr3Upscale
int32 sgnCamera = -1;           // the main window's camera
float sgflJitter[2];            // this frame's, in render pixels
float sgflJitterClip[2];        // the same in clip space
int sgnRenderWidth, sgnRenderHeight, sgnFullWidth, sgnFullHeight;
int sgnMaxWidth, sgnMaxHeight;          // FSR 3's render size before dynamic resolution
unsigned sgnFrame;
Matrix4x4 sgmJittered;

// Last frame's, for the motion vectors.
bool sgbHavePrevious;
double sgdPrevViewProj[16];
double sgdPrevEye[3];
bool sgbHavePreviousHero;
double sgdPrevHero[3];
int sgnPrevWidth, sgnPrevHeight;
std::chrono::steady_clock::time_point sgtPrevTime;

float sHalton(int nIndex, int nBase)
{
    float f = 1.0f, flResult = 0.0f;
    for (int i = nIndex; i > 0; i /= nBase)
    {
        f /= static_cast<float>(nBase);
        flResult += f * static_cast<float>(i % nBase);
    }
    return flResult;
}

void sToDouble(const Matrix4x4 & m, double d[16])
{
    const float * pf = &m._11;
    for (int i = 0; i < 16; i++)
    {
        d[i] = pf[i];
    }
}

void sMultiply(const double a[16], const double b[16], double out[16])
{
    for (int r = 0; r < 4; r++)
    {
        for (int c = 0; c < 4; c++)
        {
            double s = 0;
            for (int k = 0; k < 4; k++)
            {
                s += a[r * 4 + k] * b[k * 4 + c];
            }
            out[r * 4 + c] = s;
        }
    }
}

bool sInvert(const double m[16], double out[16])
{
    double a[4][8];
    for (int r = 0; r < 4; r++)
    {
        for (int c = 0; c < 8; c++)
        {
            a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1.0 : 0.0);
        }
    }
    for (int c = 0; c < 4; c++)
    {
        int nBest = c;
        for (int r = c + 1; r < 4; r++)
        {
            if (fabs(a[r][c]) > fabs(a[nBest][c]))
            {
                nBest = r;
            }
        }
        if (fabs(a[nBest][c]) < 1e-20)
        {
            return false;
        }
        for (int k = 0; k < 8; k++)
        {
            const double t = a[c][k];
            a[c][k] = a[nBest][k];
            a[nBest][k] = t;
        }
        const double d = a[c][c];
        for (int k = 0; k < 8; k++)
        {
            a[c][k] /= d;
        }
        for (int r = 0; r < 4; r++)
        {
            if (r != c)
            {
                const double f = a[r][c];
                for (int k = 0; k < 8; k++)
                {
                    a[r][k] -= f * a[c][k];
                }
            }
        }
    }
    for (int r = 0; r < 4; r++)
    {
        for (int c = 0; c < 4; c++)
        {
            out[r * 4 + c] = a[r][c + 4];
        }
    }
    return true;
}

// A point (row vector) through a view projection: 0 to 1 of the picture (y down) and the
// distance along the view. False behind the camera.
bool sProject(const double m[16], const double wp[3], double & u, double & v, double & w)
{
    const double x = wp[0] * m[0] + wp[1] * m[4] + wp[2] * m[8] + m[12];
    const double y = wp[0] * m[1] + wp[1] * m[5] + wp[2] * m[9] + m[13];
    w = wp[0] * m[3] + wp[1] * m[7] + wp[2] * m[11] + m[15];
    if (w < 1e-3)
    {
        return false;
    }
    u = x / w * 0.5 + 0.5;
    v = 0.5 - y / w * 0.5;
    return true;
}

// Where the hero is on screen this frame and how far they moved since the last (into t). The
// camera follows the hero, so the camera's motion is wrong for them: FSR 3 would smear the
// ground's motion over them.
void sHero(const double dViewProj[16], const double dInverse[16], bool bReset, D3Fsr3Frame & t)
{
    const RActor * ptRActor = RActorTryToGet(LocalPlayerRActorGet());
    if (!ptRActor)
    {
        sgbHavePreviousHero = false;
        return;
    }
    const Vector3D & wp = RActorGetClientTransform(ptRActor).wp;   // at their feet
    const AxialCylinder & cyl = ptRActor->tLocation.tWorldLocation.wcylBounds;
    // A little room for weapons and capes beyond the body's own cylinder; the ground and what
    // stands beside them must stay out, as it would move with them.
    const double dRadius = (cyl.wdRadius > 0.1f ? cyl.wdRadius : 2.0f) * 1.15 + 0.4;
    const double dHeight = (cyl.wdHeight > 0.1f ? cyl.wdHeight : 6.0f) * 1.15 + 0.5;
    const double dHero[3] = {wp.x, wp.y, wp.z};
    // Row vectors: the hero's space = (world - feet) scaled so the cylinder is radius 1, height 1.
    const double dToHero[16] = {1.0 / dRadius, 0, 0, 0, 0, 1.0 / dRadius, 0, 0, 0, 0, 1.0 / dHeight, 0,
                                -dHero[0] / dRadius, -dHero[1] / dRadius, -dHero[2] / dHeight, 1};
    double dLocal[16];
    sMultiply(dInverse, dToHero, dLocal);
    double u, v, w, uPrev, vPrev, wPrev;
    if (!sProject(dViewProj, dHero, u, v, w))
    {
        sgbHavePreviousHero = false;
        return;
    }
    const bool bMoved = !bReset && sgbHavePreviousHero && sProject(sgdPrevViewProj, sgdPrevHero, uPrev, vPrev, wPrev);
    memcpy(sgdPrevHero, dHero, sizeof dHero);
    sgbHavePreviousHero = true;
    t.hero = 1;
    for (int i = 0; i < 16; i++)
    {
        t.heroLocal[i] = static_cast<float>(dLocal[i]);
    }
    t.heroFloor = static_cast<float>(0.3 / dHeight);  // the ground under their feet, give or take a slope
    t.heroMotion[0] = bMoved ? static_cast<float>(uPrev - u) : 0.0f;
    t.heroMotion[1] = bMoved ? static_cast<float>(vPrev - v) : 0.0f;
}

// The scale chosen, or 0 for off (or not drawn by this renderer).
float sScale()
{
    if (!d3_fsr3_upscale || !d3_renderer_filters || !(d3_renderer_filters() & 8))
    {
        return 0.0f;
    }
    const int nMode = d3_mod_int("fsr3", 0);
    return nMode > 0 && nMode < static_cast<int>(sizeof kScales / sizeof kScales[0]) ? kScales[nMode] : 0.0f;
}

}  // namespace

// Whether FSR 3 is drawing this frame's 3D picture (the game's FXAA is skipped then).
bool D3ModFsr3Active()
{
    return sgbActive;
}

// Called by sRenderScenes before the 3D picture is drawn, with the part of the targets it is
// drawn in: made smaller when FSR 3 is on, and the jitter started.
void D3ModFsr3Viewport(RWindow & tRWindow, IRect2D & rectViewport3D)
{
    sgbActive = false;
    const float flScale = sScale();
    if (flScale <= 0.0f || GetRWindowMgr()->GetCurrentRWindowID() != RWindowMainWindow || rectViewport3D.left != 0 ||
        rectViewport3D.top != 0)
    {
        sgbHavePrevious = false;
        if (d3_scene_lod_bias && GetRWindowMgr()->GetCurrentRWindowID() == RWindowMainWindow)
        {
            d3_scene_lod_bias(0.0f);
        }
        return;
    }
    // The full size comes from the target itself: the game's own variable resolution may have
    // shrunk the rect already (dynamic resolution, src/mods/dynamic_res.cpp). FSR 3's render
    // size is the full size over the mode's scale, times the share the game drew (1 when off):
    // FSR 3 takes a render size that moves from frame to frame below its largest.
    uint32 dwFullWidth = 0, dwFullHeight = 0;
    {
        ScopedTextureDefinitionLockR pdefTex(tRWindow.GetDefaultColorTarget());
        gptGFXAPI->GetRenderTargetCurrentResolution(pdefTex->tTexData.htex, dwFullWidth, dwFullHeight);
    }
    const int nFullWidth = static_cast<int>(dwFullWidth), nFullHeight = static_cast<int>(dwFullHeight);
    if (nFullWidth < 64 || nFullHeight < 64)
    {
        return;
    }
    sgnFullWidth = nFullWidth;
    sgnFullHeight = nFullHeight;
    sgnMaxWidth = static_cast<int>(floorf(static_cast<float>(nFullWidth) / flScale + 0.5f));
    sgnMaxHeight = static_cast<int>(floorf(static_cast<float>(nFullHeight) / flScale + 0.5f));
    float flShare = static_cast<float>(rectViewport3D.right) / static_cast<float>(nFullWidth);
    flShare = flShare > 1.0f ? 1.0f : flShare < 0.5f ? 0.5f : flShare;
    sgnRenderWidth = static_cast<int>(floorf(static_cast<float>(sgnMaxWidth) * flShare + 0.5f));
    sgnRenderHeight = static_cast<int>(floorf(static_cast<float>(sgnMaxHeight) * flShare + 0.5f));
    sgnRenderWidth = sgnRenderWidth < 64 ? 64 : sgnRenderWidth;
    sgnRenderHeight = sgnRenderHeight < 64 ? 64 : sgnRenderHeight;
    rectViewport3D.Set(0, 0, sgnRenderWidth, sgnRenderHeight);
    // AMD's texture mip bias for a picture rendered below the output size: log2(render / output)
    // - 1, so textures keep the detail of the full size (issue #162: static detail looked
    // softer). D3_FSR3_MIP_BIAS=<n> sets it, 0 for none.
    if (d3_scene_lod_bias)
    {
        static const char * szBias = getenv("D3_FSR3_MIP_BIAS");
        float flBias = 0.0f;
        if (szBias && *szBias)
        {
            flBias = static_cast<float>(atof(szBias));
        }
        else if (sgnRenderWidth < nFullWidth)
        {
            flBias = log2f(static_cast<float>(sgnRenderWidth) / static_cast<float>(nFullWidth)) - 1.0f;
        }
        d3_scene_lod_bias(flBias);
    }

    // AMD's jitter: a Halton (2, 3) sequence, more phases the more the picture is scaled.
    const float flRatio = static_cast<float>(nFullWidth) / static_cast<float>(sgnRenderWidth);
    int nPhases = static_cast<int>(8.0f * flRatio * flRatio);
    nPhases = nPhases < 1 ? 1 : nPhases;
    const int nIndex = static_cast<int>(sgnFrame++ % static_cast<unsigned>(nPhases)) + 1;
    sgflJitter[0] = sHalton(nIndex, 2) - 0.5f;
    sgflJitter[1] = sHalton(nIndex, 3) - 0.5f;
    // Clip space has y up, the picture's rows run down.
    sgflJitterClip[0] = 2.0f * sgflJitter[0] / static_cast<float>(sgnRenderWidth);
    sgflJitterClip[1] = -2.0f * sgflJitter[1] / static_cast<float>(sgnRenderHeight);
    sgnCamera = tRWindow.GetCameraIndex();
    sgbActive = true;
    CameraManagerRestoreCurrentCameraToMainCamera();      // loads the jittered projection
}

// Called where CameraManagerSetCurrentCamera loads a camera's projection: the main camera's
// moved by this frame's jitter while FSR 3 draws the 3D picture. Clip x and y gain the jitter
// times w (row vectors: column 4 of the matrix is w).
const Matrix4x4 & D3ModFsr3Projection(int32 nCameraIndex, const Matrix4x4 & m)
{
    if (!sgbActive || nCameraIndex != sgnCamera)
    {
        return m;
    }
    sgmJittered = m;
    sgmJittered._11 += sgflJitterClip[0] * m._14;
    sgmJittered._21 += sgflJitterClip[0] * m._24;
    sgmJittered._31 += sgflJitterClip[0] * m._34;
    sgmJittered._41 += sgflJitterClip[0] * m._44;
    sgmJittered._12 += sgflJitterClip[1] * m._14;
    sgmJittered._22 += sgflJitterClip[1] * m._24;
    sgmJittered._32 += sgflJitterClip[1] * m._34;
    sgmJittered._42 += sgflJitterClip[1] * m._44;
    return sgmJittered;
}

// Called by sRenderScenes once the game has stretched its 3D picture (snoSource) over the
// window texture: FSR 3's picture goes over that. The jitter stops here, before the HUD.
void D3ModFsr3Upscale(RWindow & tRWindow, const IRect2D & rectViewport3D, SNO snoSource)
{
    if (!sgbActive)
    {
        return;
    }
    sgbActive = false;
    if (d3_scene_lod_bias)
    {
        d3_scene_lod_bias(0.0f);    // the HUD and the rest keep their textures as they are
    }
    const Camera & cam = CameraManagerGetCamera(sgnCamera);
    double dView[16], dProj[16], dViewProj[16], dInverse[16], dViewInverse[16];
    sToDouble(cam.mView, dView);
    sToDouble(cam.mProjection, dProj);
    sMultiply(dView, dProj, dViewProj);
    if (!sInvert(dViewProj, dInverse) || !sInvert(dView, dViewInverse))
    {
        sgbHavePrevious = false;
        return;
    }
    const double dEye[3] = {dViewInverse[12], dViewInverse[13], dViewInverse[14]};
    const auto tNow = std::chrono::steady_clock::now();
    const float flDeltaMs = sgbHavePrevious ? std::chrono::duration<float, std::milli>(tNow - sgtPrevTime).count() : 16.7f;
    // A fresh start when the size changed, after a pause, or when the camera jumped (a
    // waypoint, a new area, a cut).
    // (A render size that moved with dynamic resolution needs no fresh start; a new largest does.)
    bool bReset = !sgbHavePrevious || sgnPrevWidth != sgnMaxWidth || sgnPrevHeight != sgnMaxHeight || flDeltaMs > 250.0f;
    if (!bReset)
    {
        const double dx = dEye[0] - sgdPrevEye[0], dy = dEye[1] - sgdPrevEye[1], dz = dEye[2] - sgdPrevEye[2];
        bReset = dx * dx + dy * dy + dz * dz > 10.0 * 10.0;
    }
    // Row vectors: previous clip = clip * inverse(view proj) * previous view proj. Its rows
    // in order are the same matrix column-major for the shader (column vectors).
    double dReproject[16];
    sMultiply(dInverse, bReset ? dViewProj : sgdPrevViewProj, dReproject);
    D3Fsr3Frame t = {};
    sHero(dViewProj, dInverse, bReset, t);
    memcpy(sgdPrevViewProj, dViewProj, sizeof dViewProj);
    memcpy(sgdPrevEye, dEye, sizeof dEye);
    sgnPrevWidth = sgnMaxWidth;
    sgnPrevHeight = sgnMaxHeight;
    sgtPrevTime = tNow;
    sgbHavePrevious = true;

    {
        ScopedTextureDefinitionLockR pdefColor(snoSource);
        ScopedTextureDefinitionLockR pdefDepth(tRWindow.GetDefaultDepthTarget());
        const NVNTexInfo * ptColor = reinterpret_cast<const NVNTexInfo *>(pdefColor->tTexData.htex);
        const NVNTexInfo * ptDepth = reinterpret_cast<const NVNTexInfo *>(pdefDepth->tTexData.htex);
        t.color = ptColor ? ptColor->ptTexture : nullptr;
        t.depth = ptDepth ? ptDepth->ptTexture : nullptr;
    }
    t.renderWidth = rectViewport3D.right - rectViewport3D.left;
    t.renderHeight = rectViewport3D.bottom - rectViewport3D.top;
    t.maxRenderWidth = sgnMaxWidth > t.renderWidth ? sgnMaxWidth : t.renderWidth;
    t.maxRenderHeight = sgnMaxHeight > t.renderHeight ? sgnMaxHeight : t.renderHeight;
    t.jitter[0] = sgflJitter[0];
    t.jitter[1] = sgflJitter[1];
    for (int i = 0; i < 16; i++)
    {
        t.reproject[i] = static_cast<float>(dReproject[i]);
    }
    // GfxBuildPerspectiveProjectionMatrix: _33 = -+Q, _43 = -Q near, with Q = far / (far - near).
    const Matrix4x4 & p = cam.mProjection;
    const float flQ = fabsf(p._33);
    const float flNear = flQ > 0 ? fabsf(p._43) / flQ : 0.1f;
    t.nearPlane = flNear > 1e-4f ? flNear : 0.1f;
    t.farPlane = flQ > 1.0001f ? flQ * t.nearPlane / (flQ - 1.0f) : 10000.0f;
    t.fovY = p._22 > 0 ? 2.0f * atanf(1.0f / p._22) : 1.0f;
    t.deltaMs = flDeltaMs;
    t.reset = bReset ? 1 : 0;
    static bool s_bLogged;
    if (!s_bLogged)
    {
        s_bLogged = true;
        fprintf(stderr, "fsr3: 3D picture %dx%d of %dx%d, near %g far %g, field of view %g\n", t.renderWidth, t.renderHeight,
                sgnFullWidth, sgnFullHeight, t.nearPlane, t.farPlane, t.fovY);
    }
    if (!d3_fsr3_upscale(&t))
    {
        sgbHavePrevious = false;
    }
}
