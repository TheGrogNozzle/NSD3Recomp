// Stand-in for the Metal driver (../metal/nvn_metal.mm) on platforms that do not have one
// yet (Linux, Windows). It defines the same entry points so the program links; the null
// driver (../null/nvn_null.cpp) then runs on its own: the game runs, nothing is drawn.
// Replace it with a real renderer for the platform (docs/ROADMAP.md, milestone 9).
#include "../null/nvn_null.h"

extern "C" const d3_nvn_entry d3_nvn_metal_overrides[] = {
    { nullptr, nullptr },
};

// 0: no renderer, so the null driver's entries are used for everything.
extern "C" int d3_nvn_metal_start(void)
{
    return 0;
}

// Screenshots, frame counting and picture filters (src/mods/dev.cpp, filters.cpp, mouse.cpp).
extern "C" void d3_capture_next(const char *) {}
extern "C" unsigned d3_captures_done(void) { return 0; }
extern "C" unsigned d3_frames_presented(void) { return 0; }
extern "C" int d3_image_stitch(const char *, const char * const *, int, int, int, int, float) { return 0; }
extern "C" void d3_scene_filters(const void *) {}
extern "C" void d3_set_upscale(int) {}
extern "C" int d3_renderer_filters(void) { return 0; }  // no filter pass: the Options menu hides the looks
extern "C" int d3_fsr3_upscale(const void *) { return 0; }  // no FSR 3; Apple's linker wants a definition (src/mods/fsr3.cpp)
extern "C" void d3_loading_frame(double) {}    // no window to show it in
extern "C" void d3_present_size(int * width, int * height)
{
    if (width)
        *width = 1280;
    if (height)
        *height = 720;
}
