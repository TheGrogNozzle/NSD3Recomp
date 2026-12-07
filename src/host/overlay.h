// The overlay menu (src/host/overlay.cpp): our own menu, drawn with Dear ImGui over the game's
// picture by the renderer, opened with F10 or a controller's two middle buttons together
// (Back + Start, View + Menu, Share/touchpad + Options, Minus + Plus). While it is open the
// game gets an idle controller and no keys or mouse.
//
// Its pages are the Mods settings rows (src/mods/mod_rows.h) and menu files that players and
// mods write (overlay_menu.cpp; docs/OVERLAY.md). Builds without D3_OVERLAY (Android, iOS,
// headless) have none of this: overlay_stub.cpp answers "closed" to everything.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whether the menu is open. Any thread.
int d3_overlay_is_open(void);
// Opens or closes it. Any thread.
void d3_overlay_toggle(void);

// Main thread (src/host/window.cpp). Input while the menu is open, as plain values so this
// header needs no SDL. Each returns nonzero when the overlay took it (the game must not
// see it), which is always while the menu is open.
enum { D3_OVERLAY_MOUSE_LEFT, D3_OVERLAY_MOUSE_RIGHT, D3_OVERLAY_MOUSE_MIDDLE };
int d3_overlay_key(int sdlScancode, int down, int sdlKeymod);  // SDL_Scancode and SDL_Keymod values
int d3_overlay_text(const char * utf8);
int d3_overlay_mouse_move(float x, float y);                 // fractions of the window, 0..1
int d3_overlay_mouse_button(int button, int down);
int d3_overlay_mouse_wheel(float x, float y);
// Player one's controller each sample (D3_PAD_* bits, sticks -32767..32767 with up
// positive), so the menu can be used with it.
void d3_overlay_pad(uint64_t buttons, int leftX, int leftY, int rightX, int rightY);

// Render thread (the renderers). Starts a frame of the given size in pixels and builds the
// menu; returns nonzero when there is something to draw, then ImGui::GetDrawData() has it.
// The renderer's own ImGui backend must be set up and its NewFrame called first.
int d3_overlay_frame(int width, int height);
// Makes the ImGui context, if not made yet: a renderer calls it before setting up its backend.
void d3_overlay_context(void);

#ifdef __cplusplus
}
#endif
