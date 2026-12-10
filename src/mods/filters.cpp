// Picture filters (D3_MOD_FILTERS): looks and effects drawn over the finished 3D picture,
// before the game draws its HUD, so health globes, menus and text stay as they are.
//
// CGame.cpp's sRenderScenes ends the 3D picture by drawing it (after bloom, tonemapping
// and FXAA) into the swap chain with the upscale shader; the HUD is drawn over it after
// that. DecompSources.cmake has D3ModSceneFilters called right there. It asks the Metal
// renderer (d3_scene_filters, src/gfx/metal/nvn_metal.mm) to run its filter pass on the swap
// chain, reading the picture and the scene's depth buffer (the last depth target the game
// drew with, which the HUD pass only clears later), with the main camera's projection.
//
// The filters can be changed while the game runs, from Options > Mods: Looks: each is
// a setting (src/compat/d3_mod_settings.h) named filter_<name>:
//   look       none, vivid, gritty, noir, sepia, warm, cold or bleach (a colour grade)
//   strength   how much of the look, 0 to 1
//   vignette, grain, fringe (colour fringing at the edges), crt (scanlines)   0 to 1
//   pixel      0, or the size of the pixels for a pixel-art look (2 to 8)
//   tiltshift  0 to 1: blurs the top and bottom of the picture, which makes the world look
//              like a miniature model
//   ao         0 to 1: ambient occlusion, shading where things meet (from the depth buffer)
//   fog        0 to 1: haze that thickens with distance
//   outline    0 to 1: dark lines where the depth jumps, a cel-shaded look
//   retro      1: the Darkening of Tristram's Diablo 1 look everywhere (see below)
//   upscale    1: Apple's MetalFX upscaler from the game's picture to the window's size
//   colorblind none, protanopia, deuteranopia or tritanopia: the PC game's colour-blind
//              correction (daltonization), on Options > Mods: Accessibility; sim_<kind> shows
//              what a player with that kind of colour blindness sees, to check the correction
// Unset ones are off.
//
// retro: 2.7.7 still has the 2017 anniversary event's filter, which the Darkening of
// Tristram dungeon switches on through its weather (its colour grading's fRetro): low
// resolution with dithering, fewer animation frames, grey lights, eight-way turning. The
// dungeon's look is as much its weather's colour grade and lights, so with retro on every
// world is given that weather (D3ModFiltersWeather, called from Weather::Update). Flipping
// only the retro switch (the debug render mode DRM_RETRO does) left other worlds dim and grey.
#include "X/Client/Camera/Camera.h"
#include "X/Client/RWindow.h"
#include "X/Client/Weather.h"
#include "X/Client/Definitions/WeatherDefinition.h"
#include "X/Common/Game.h"
#include "X/Sigma/Math/Matrix.h"
#include "X/Sigma/Math/Rect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <string>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp
const Camera & CameraManagerGetCamera(const int32 nCameraIndex);   // X/Client/Camera/CameraManager.cpp

// Shared with src/gfx/metal/nvn_metal.mm (keep the two in step).
struct D3SceneFilters
{
    int look;           // 0 none, 1 vivid, 2 gritty, 3 noir, 4 sepia, 5 warm, 6 cold, 7 bleach
    float strength;
    float vignette, grain, fringe, crt, pixel;
    float tiltshift, ao, fog, outline;
    int upscale;
    float proj[4];      // the projection's _11, _22, _33 (times _34's sign) and _43, to turn depth into distance
    int width, height;  // the part of the depth buffer the 3D picture used
    int colorblind;     // 0 off, 1-3 correct (daltonize) protanopia, deuteranopia, tritanopia,
                        // 11-18 simulate (kColorblind): the game's DebugColorBlindMode + 10
};
extern "C" __attribute__((weak)) void d3_scene_filters(const D3SceneFilters * ptFilters);
extern "C" __attribute__((weak)) void d3_set_upscale(int nOn);

namespace {

D3SceneFilters sgtFilters;
bool sgbRetro;
bool sgbAny;            // any filter of the pass is on

const char * const kLooks[] = {"none", "vivid", "gritty", "noir", "sepia", "warm", "cold", "bleach"};

float sClamp(float f, float lo, float hi)
{
    return f < lo ? lo : f > hi ? hi : f;
}

const char * const kNames[] = {"look", "strength", "vignette", "grain", "fringe", "crt", "pixel", "tiltshift", "ao", "fog",
                               "outline", "retro", "upscale", "colorblind"};

// The colorblind setting's values: the corrections, then the simulations in the order of the
// game's DebugColorBlindMode (X/Common/Game.h), whose matrices the shaders use (PostFX.cpp's
// sGetColorBlindTransform).
const struct
{
    const char * szName;
    int nMode;
} kColorblind[] = {{"none", 0},
                   {"protanopia", 1},
                   {"deuteranopia", 2},
                   {"tritanopia", 3},
                   {"sim_protanopia", 11},
                   {"sim_protanomaly", 12},
                   {"sim_deuteranopia", 13},
                   {"sim_deuteranomaly", 14},
                   {"sim_tritanopia", 15},
                   {"sim_tritanomaly", 16},
                   {"sim_achromatopsia", 17},
                   {"sim_achromatomaly", 18}};

const char * sColorblindName(int nMode)
{
    for (const auto & t : kColorblind)
    {
        if (t.nMode == nMode)
        {
            return t.szName;
        }
    }
    return "none";
}

void sSet(D3SceneFilters & t, bool & bRetro, const char * szName, const char * szValue)
{
    const float f = static_cast<float>(atof(szValue));
    if (strcmp(szName, "look") == 0)
    {
        for (int i = 0; i < 8; i++)
        {
            if (strcmp(szValue, kLooks[i]) == 0)
            {
                t.look = i;
            }
        }
    }
    else if (strcmp(szName, "strength") == 0) t.strength = *szValue ? sClamp(f, 0, 1) : 1.0f;
    else if (strcmp(szName, "vignette") == 0) t.vignette = sClamp(f, 0, 1);
    else if (strcmp(szName, "grain") == 0) t.grain = sClamp(f, 0, 1);
    else if (strcmp(szName, "fringe") == 0) t.fringe = sClamp(f, 0, 1);
    else if (strcmp(szName, "crt") == 0) t.crt = sClamp(f, 0, 1);
    else if (strcmp(szName, "pixel") == 0) t.pixel = f >= 2 ? sClamp(f, 2, 8) : 0;
    else if (strcmp(szName, "tiltshift") == 0) t.tiltshift = sClamp(f, 0, 1);
    else if (strcmp(szName, "ao") == 0) t.ao = sClamp(f, 0, 1);
    else if (strcmp(szName, "fog") == 0) t.fog = sClamp(f, 0, 1);
    else if (strcmp(szName, "outline") == 0) t.outline = sClamp(f, 0, 1);
    else if (strcmp(szName, "retro") == 0) bRetro = f != 0;
    else if (strcmp(szName, "upscale") == 0) t.upscale = f != 0;
    else if (strcmp(szName, "colorblind") == 0)
    {
        for (const auto & tMode : kColorblind)
        {
            if (strcmp(szValue, tMode.szName) == 0)
            {
                t.colorblind = tMode.nMode;
            }
        }
    }
}

void sTake(const D3SceneFilters & t, bool bRetro)
{
    const bool bChanged = memcmp(&t, &sgtFilters, sizeof t) != 0 || bRetro != sgbRetro;
    sgtFilters = t;
    sgbRetro = bRetro;
    sgbAny = (t.look && t.strength > 0) || t.vignette || t.grain || t.fringe || t.crt || t.pixel ||
             t.tiltshift || t.ao || t.fog || t.outline || t.colorblind;
    if (bChanged)
    {
        fprintf(stderr, "filters: look %s %.2f, vignette %.2f, grain %.2f, fringe %.2f, crt %.2f, pixel %.0f, "
                        "tilt-shift %.2f, ao %.2f, fog %.2f, outline %.2f, retro %s, upscale %s, colorblind %s\n",
                kLooks[t.look], t.strength, t.vignette, t.grain, t.fringe, t.crt, t.pixel, t.tiltshift, t.ao, t.fog,
                t.outline, bRetro ? "on" : "off", t.upscale ? "on" : "off", sColorblindName(t.colorblind));
        if (d3_set_upscale)
        {
            d3_set_upscale(t.upscale);
        }
    }
}

// The filter_<name> settings.
void sReadSettings()
{
    D3SceneFilters t = {};
    t.strength = 1.0f;
    bool bRetro = false;
    for (const char * szName : kNames)
    {
        char szKey[32];
        snprintf(szKey, sizeof szKey, "filter_%s", szName);
        sSet(t, bRetro, szName, d3_mod_str(szKey));
    }
    sTake(t, bRetro);
}

// A file of "name value" lines (D3_FILTERS, for captures).
void sReadFile(const char * szPath)
{
    D3SceneFilters t = {};
    t.strength = 1.0f;
    bool bRetro = false;
    if (FILE * ptFile = fopen(szPath, "rb"))
    {
        char szLine[128];
        while (fgets(szLine, sizeof szLine, ptFile))
        {
            char szName[32], szValue[32];
            if (sscanf(szLine, "%31s %31s", szName, szValue) == 2)
            {
                sSet(t, bRetro, szName, szValue);
            }
        }
        fclose(ptFile);
    }
    sTake(t, bRetro);
}

// Reads the settings when they have changed; D3_FILTERS, when set at start-up, names a file
// to read instead (for captures), read again when it changes (checked twice a second).
void sUpdate()
{
    static unsigned s_nCalls;
    static const char * szEnv = getenv("D3_FILTERS");
    if (!szEnv || !*szEnv)
    {
        static unsigned s_nGeneration = ~0u;
        const unsigned nGeneration = d3_mod_generation();
        if (nGeneration != s_nGeneration)
        {
            s_nGeneration = nGeneration;
            sReadSettings();
        }
        return;
    }
    static time_t s_tLast = -1;
    static long s_nLastNs = -1;
    if (s_nCalls++ % 30 != 0)
    {
        return;
    }
    struct stat st;
    const bool bExists = stat(szEnv, &st) == 0;
#if defined(__APPLE__)
    const time_t tNow = bExists ? st.st_mtimespec.tv_sec : 0;
    const long nNowNs = bExists ? st.st_mtimespec.tv_nsec : 0;
#elif defined(_WIN32)
    // Windows' stat has whole seconds only; the size changes with nearly every edit too.
    const time_t tNow = bExists ? st.st_mtime : 0;
    const long nNowNs = bExists ? static_cast<long>(st.st_size) : 0;
#else
    const time_t tNow = bExists ? st.st_mtim.tv_sec : 0;
    const long nNowNs = bExists ? st.st_mtim.tv_nsec : 0;
#endif
    if (tNow == s_tLast && nNowNs == s_nLastNs)
    {
        return;
    }
    s_tLast = tNow;
    s_nLastNs = nNowNs;
    sReadFile(szEnv);
}

// The Darkening of Tristram dungeon's weather (p43_AD_Cathedral_Level_01's): its colour
// grade, its lights and its retro switch (ColorCorrectionParams fRetro).
const SNO kRetroWeather = 453221;

}  // namespace

// Called by Weather::Update (X/Client/Weather.cpp, patched by DecompSources.cmake) with the
// weather the hero's spot would have: with retro on, every world gets the anniversary
// dungeon's instead.
SNO D3ModFiltersWeather(SNO snoWeather)
{
    return sgbRetro && snoWeather != SNO_NONE ? kRetroWeather : snoWeather;
}

// Called by sRenderScenes (X/Client/CGame.cpp) once the 3D picture is in the swap chain and
// before the HUD is drawn over it.
void D3ModSceneFilters(RWindow & tRWindow, const IRect2D & rectViewport3D)
{
    sUpdate();
    if (!sgbAny || !d3_scene_filters)
    {
        return;
    }
    // The main camera's projection: the one loaded now is the full-screen passes' identity.
    const Matrix4x4 & m = CameraManagerGetCamera(tRWindow.GetCameraIndex()).mProjection;
    sgtFilters.proj[0] = m._11;
    sgtFilters.proj[1] = m._22;
    // NVN's depth runs 0 to 1 here (NEAR_IS_ZERO), so a depth d is _33 + _43 / w with w
    // the distance (w = z * _34, _34 being 1 or -1): w = _43 / (d - _33 * _34).
    sgtFilters.proj[2] = m._34 < 0 ? -m._33 : m._33;
    sgtFilters.proj[3] = m._43;
    static bool s_bLogged;
    if (!s_bLogged)
    {
        s_bLogged = true;
        fprintf(stderr, "filters: projection _11 %g _22 %g _33 %g _34 %g _43 %g _44 %g; 3D picture %dx%d\n", m._11, m._22,
                m._33, m._34, m._43, m._44, rectViewport3D.right - rectViewport3D.left, rectViewport3D.bottom - rectViewport3D.top);
    }
    sgtFilters.width = rectViewport3D.right - rectViewport3D.left;
    sgtFilters.height = rectViewport3D.bottom - rectViewport3D.top;
    d3_scene_filters(&sgtFilters);
}
