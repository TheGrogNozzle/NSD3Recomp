// No overlay menu in this build (cmake/Overlay.cmake: phones, tablets, headless builds, or
// D3_OVERLAY=OFF): it is never open and takes no input.
#include "host/overlay.h"

extern "C" int d3_overlay_is_open(void) { return 0; }
extern "C" void d3_overlay_toggle(void) {}
extern "C" int d3_overlay_key(int, int, int) { return 0; }
extern "C" int d3_overlay_text(const char *) { return 0; }
extern "C" int d3_overlay_mouse_move(float, float) { return 0; }
extern "C" int d3_overlay_mouse_button(int, int) { return 0; }
extern "C" int d3_overlay_mouse_wheel(float, float) { return 0; }
extern "C" void d3_overlay_pad(uint64_t, int, int, int, int) {}
extern "C" int d3_overlay_frame(int, int) { return 0; }
extern "C" void d3_overlay_context(void) {}
