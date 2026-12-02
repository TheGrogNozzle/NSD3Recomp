// What the game's patched lines need from the mods' settings beyond a value
// (src/compat/d3_mod_settings.h; cmake/DecompSources.cmake).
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
