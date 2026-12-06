// What the game's patched lines need from the mods' settings beyond a value
// (src/compat/d3_mod_settings.h; cmake/DecompSources.cmake).
#include <math.h>
#include <stddef.h>

// The game gives its screen-sized buffers a fixed budget, sized for 1600x900
// (GRAPHICS_PERSISTENT_MEMORY_SIZE, X/Sigma/Memory/SigmaMemory.cpp). It is raised in
// proportion to the render size's pixels (never lowered, and kept under 2 GB, which is as
// far as the heap's 32-bit sizes are known to be safe), and by 128 MB for the Graphics
// mod's Shadows: two 2048-texel colour targets (32 MB each) and a depth target (16 MB),
// 60 MB more than at 1024.
size_t D3ModGraphicsBudget()
{
    const unsigned long long kSwitch = 390070272;  // 0x17400000
    unsigned long long budget = kSwitch;
    unsigned long long pixels = static_cast<unsigned long long>(d3_mod_start_dim("render_size", 0, 1600)) *
                                static_cast<unsigned long long>(d3_mod_start_dim("render_size", 1, 900));
    if (pixels > 1440000)
    {
        budget = kSwitch * pixels / 1440000;
    }
    if (budget > 2013265920)
    {
        budget = 2013265920;
    }
    budget = budget / 1048576 * 1048576;
    if (d3_mod_start_has("graphics", "Shadows"))
    {
        budget += 134217728;
    }
    return static_cast<size_t>(budget);
}

// The render size's shape, width over height (1600x900 when unset).
static float sRenderAspect()
{
    return static_cast<float>(d3_mod_start_dim("render_size", 0, 1600)) /
           static_cast<float>(d3_mod_start_dim("render_size", 1, 900));
}

// The game's cameras keep their height of view whatever the screen's shape, so a screen
// taller than 16:9 (16:10, the Steam Deck's) would see less to the sides. A camera drawing the
// whole screen (its shape is the render size's; a UI picture of another shape is left alone)
// gets a taller view instead, as wide as at 16:9. <aFOV> is the vertical angle, in radians.
static const float kWide = 16.0f / 9.0f;

static float sTallFOV(float aFOV, float flAspect)
{
    return 2.0f * atanf(tanf(aFOV * 0.5f) * kWide / flAspect);
}

float D3ModTallFOV(float aFOV, float flAspectRatio)
{
    const float flScreen = sRenderAspect();
    if (flScreen >= kWide - 0.01f || fabsf(flAspectRatio - flScreen) > 0.001f)
    {
        return aFOV;
    }
    return sTallFOV(aFOV, flScreen);
}

// The area around a player that the game loads scenes for (X/Common/SceneCommon.cpp) is a
// camera's view at a fixed 1366x768. It takes the render size's shape when that is wider, and
// the taller view when it is taller, so nothing at the screen's edges is left unloaded.
float D3ModSceneView(float & aFOV, float flAspectRatio)
{
    const float flScreen = sRenderAspect();
    if (flScreen > flAspectRatio)
    {
        return flScreen;
    }
    if (flScreen < kWide - 0.01f)
    {
        aFOV = sTallFOV(aFOV, flScreen);
    }
    return flAspectRatio;
}

// The menus' backdrop camera (X/Client/Battlenet/Subsystems/FrontendBackgroundCameraManager.cpp):
// on a wider screen, 16:9's width of view (a narrower vertical angle, so the painted scene
// fills the screen); on a taller one the game's own angle, undoing D3ModTallFOV's change.
float D3ModMenuFOV(float aFOV, float flAspectRatio)
{
    if (flAspectRatio > kWide + 0.01f)
    {
        return sTallFOV(aFOV, flAspectRatio);
    }
    if (D3ModTallFOV(aFOV, flAspectRatio) != aFOV)
    {
        return 2.0f * atanf(tanf(aFOV * 0.5f) * flAspectRatio / kWide);
    }
    return aFOV;
}

// The menus' backdrop on a screen wider than 21:9: drawn at 21:9 in the middle. Returns the
// shape to draw at, and in <flSide> the fraction of the width left out on each side.
float D3ModMenuAspect(float flAspectRatio, float & flSide)
{
    const float kUltrawide = 64.0f / 27.0f;
    flSide = 0.0f;
    if (flAspectRatio <= kUltrawide + 0.01f)
    {
        return flAspectRatio;
    }
    flSide = (1.0f - kUltrawide / flAspectRatio) * 0.5f;
    return kUltrawide;
}
