// What the game's patched lines need from the mods' settings beyond a value
// (src/compat/d3_mod_settings.h; cmake/DecompSources.cmake).
#include <math.h>
#include <stddef.h>

// The shadow map's size in texels a side (setting shadow_size, at the next start): 1024 (the
// Switch's), 2048 or 4096. Unset, the Graphics mod's Shadows item picks 2048 (on) or 1024.
int D3ModShadowSize()
{
    const int nSize = d3_mod_start_int("shadow_size", -1);
    if (nSize == 1024 || nSize == 2048 || nSize == 4096)
    {
        return nSize;
    }
    return d3_mod_start_has("graphics", "Shadows") ? 2048 : 1024;
}

// The game gives its screen-sized buffers a fixed budget, sized for 1600x900
// (GRAPHICS_PERSISTENT_MEMORY_SIZE, X/Sigma/Memory/SigmaMemory.cpp). It is raised in
// proportion to the render size's pixels (never lowered, and kept under 2 GB, which is as
// far as the heap's 32-bit sizes are known to be safe), and for a shadow map bigger than the
// Switch's 1024: its two 16-bit colour targets (8 bytes a texel) and depth target (4 bytes)
// take 20 MB at 1024, 80 MB at 2048 (128 MB more is given) and 320 MB at 4096 (512 MB more).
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
    const int nShadow = D3ModShadowSize();
    if (nShadow >= 4096)
    {
        budget += 536870912;
    }
    else if (nShadow >= 2048)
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
// fills the screen), zoomed in at most 1.6 times so the hero's head stays in at 32:9; on a
// taller one the game's own angle, undoing D3ModTallFOV's change.
float D3ModMenuFOV(float aFOV, float flAspectRatio)
{
    if (flAspectRatio > kWide + 0.01f)
    {
        return sTallFOV(aFOV, fminf(flAspectRatio, kWide * 1.6f));
    }
    if (D3ModTallFOV(aFOV, flAspectRatio) != aFOV)
    {
        return 2.0f * atanf(tanf(aFOV * 0.5f) * flAspectRatio / kWide);
    }
    return aFOV;
}

