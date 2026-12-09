// The host window and input devices. Everything here runs on the main thread except
// d3_input_read, which any thread may call.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Switch controller state in the Switch's own terms.
struct d3_pad_state {
    uint64_t buttons;           // bit numbers below
    int32_t leftX, leftY;       // -32767..32767, up and right positive
    int32_t rightX, rightY;
    int connected;
};

enum {
    D3_PAD_A = 0, D3_PAD_B, D3_PAD_X, D3_PAD_Y, D3_PAD_STICK_L, D3_PAD_STICK_R, D3_PAD_L, D3_PAD_R,
    D3_PAD_ZL, D3_PAD_ZR, D3_PAD_PLUS, D3_PAD_MINUS, D3_PAD_LEFT, D3_PAD_UP, D3_PAD_RIGHT, D3_PAD_DOWN
};

// The controller scheme, chosen when the window opens (D3_CONTROLLER_SCHEME, controller.txt
// in the save folder, or the first controller's kind): which face button confirms, and
// which buttons the game's prompts show (src/mods/controller_icons.cpp). Any thread.
enum { D3_SCHEME_SWITCH = 0, D3_SCHEME_XBOX = 1, D3_SCHEME_PLAYSTATION = 2 };
int d3_controller_scheme(void);
// The scheme when neither D3_CONTROLLER_SCHEME nor controller.txt names one ("switch",
// "xbox", "playstation" or "auto"); the Controller Icons mod sets it before the window
// opens. The string must last.
void d3_controller_scheme_default(const char * scheme);
// The game is running from the PS4's data (tools/ps4): controllers then use the PS4's buttons
// for the menus, as its help text and button pictures show (see window.cpp). The Loose Files
// mod calls it once the game's file list shows the PS4's archives. Any thread.
void d3_set_ps4_data(void);

// Opens the window. Does nothing when D3_HEADLESS is set or no display is available.
void d3_window_create(void);

// The window's Metal layer (a CAMetalLayer), or null when there is no window.
void * d3_window_metal_layer(void);
// The SDL_Window itself (for the Vulkan renderer's surface), or null when there is none.
void * d3_window_sdl(void);

// The refresh rate of the display the window is on, in Hz, or 0 when unknown.
int d3_window_refresh(void);

// Nonzero while the window is minimised (nothing of it is shown).
int d3_window_minimized(void);

// Handles pending window and input events. Call once per frame on the main thread.
// Returns nonzero once the user has asked to quit (closed the window).
int d3_window_pump(void);

// The current state of player 1's controller: the first game controller, if one is
// attached, combined with the keyboard.
void d3_input_read(struct d3_pad_state * out);
// Player <player>'s controller (0-3; 0 is d3_input_read's). Not connected when that player
// has none.
void d3_input_read_player(int player, struct d3_pad_state * out);
// A word that tells player <player>'s controller (0-3) apart on later starts: "serial:..." where
// SDL reports a serial number, else "model:<SDL GUID>", which pads of one model share. Empty
// (returns 0) when that player has no game controller. Any thread.
int d3_input_player_key(int player, char * out, int size);

// While captured, d3_input_read gives an idle controller (connected, nothing held), so the
// game ignores the pad, and d3_input_read_raw still gives the real state. The developer
// tools' free camera captures it. Any thread.
void d3_input_capture(int on);
void d3_input_read_raw(struct d3_pad_state * out);

// Typing into the game's own text field (the Name Entry mod, src/mods/name_entry.cpp).
// While on, the keyboard no longer acts as player 1's controller: what is typed, and the
// editing keys below, are queued for d3_text_take instead. Game controllers still play.
// Main thread.
enum {
    D3_TEXT_CHARACTERS = 0,     // utf8 holds the typed text
    D3_TEXT_BACKSPACE, D3_TEXT_DELETE, D3_TEXT_LEFT, D3_TEXT_RIGHT, D3_TEXT_HOME, D3_TEXT_END,
    D3_TEXT_RETURN, D3_TEXT_ESCAPE,
};
struct d3_text_event {
    int key;
    char utf8[32];
};
void d3_text_capture(int on);
int d3_text_take(struct d3_text_event * out, int max);

// Keyboard remapping (src/host/keys.cpp; the "keys" setting). The keyboard is player one's
// controller; each of its D3_KEY_ROWS rows presses one button or pushes a stick one way:
// up, down, left, right (left stick), the same four for the right stick, A, B, X, Y, L, R,
// ZL, ZR, Plus, Minus, d-pad up, down, left, right, L3, R3. Any thread.
enum { D3_KEY_ROWS = 24 };
// A row's keys as SDL names them, ", " between ("Space, Return"); returns how many.
int d3_keys_text(int row, char * out, int size);
// The next key pressed (other than F1-F12) becomes the row's only key; Escape cancels,
// except on B's row. The row that had that key gets this row's old one. -1 cancels. After
// ten seconds without a key, it gives up.
void d3_keys_choose(int row);
int d3_keys_choosing(void);   // the row waiting for a key, or -1
unsigned d3_keys_changes(void);  // goes up whenever a key or the choosing changes
void d3_keys_reset(void);     // every row back to its default keys

// Hotkeys pressed since the last call (D3_HOTKEY_* bits), then cleared. Any thread.
// d3_hotkeys_take takes the cheat keys (F1-F3), which only the Cheats mod (D3_MOD_CHEATS)
// acts on; d3_hotkeys_take_mask takes the given ones. F5-F7 are the developer tools'
// (D3_MOD_DEV_TOOLS), with F8 and F9; F4 the chase camera's (D3_MOD_CHASE_CAMERA).
enum { D3_HOTKEY_LEVEL_MAX = 1 << 0, D3_HOTKEY_PARAGON = 1 << 1, D3_HOTKEY_GOLD = 1 << 2,
       D3_HOTKEY_CAMERA = 1 << 3, D3_HOTKEY_TARGET_NAME = 1 << 4, D3_HOTKEY_STICK_VIEW = 1 << 5,
       D3_HOTKEY_DESIGNER = 1 << 6, D3_HOTKEY_FREECAM = 1 << 7, D3_HOTKEY_CHASE_CAMERA = 1 << 8 };
int d3_hotkeys_take(void);
int d3_hotkeys_take_mask(int mask);

// Mouse events since the last call, oldest first, with the position as a fraction of the
// window (0..1; the game's image fills the window). Any thread. Only the Mouse mod
// (D3_MOD_MOUSE) reads them; unread events beyond the queue's size are dropped.
enum { D3_MOUSE_MOVE, D3_MOUSE_DOWN, D3_MOUSE_UP, D3_MOUSE_WHEEL };
enum { D3_MOUSE_LEFT, D3_MOUSE_MIDDLE, D3_MOUSE_RIGHT, D3_MOUSE_BACK, D3_MOUSE_FORWARD };
struct d3_mouse_event {
    int type;       // D3_MOUSE_*
    int button;     // D3_MOUSE_LEFT etc., for DOWN and UP
    int wheel;      // for WHEEL: steps, up positive
    float x, y;
};
int d3_mouse_take(struct d3_mouse_event * out, int max);
// Presses a pad button (D3_PAD_*) for the given time, as if on the controller.
void d3_pad_tap(int button, int milliseconds);
// Tilts the left stick by (x, y), -32767..32767 with Y up, until set back to (0, 0).
void d3_mouse_stick(int x, int y);
// Marks the first frame with a hero in a game: D3_INPUT_SCRIPT's entries after a "|" are
// timed from then. Any thread; later calls do nothing.
void d3_input_in_game(void);

// On-screen controls for touch screens (src/host/touch.cpp): a virtual controller for player one,
// on iOS and Android (D3_TOUCH=0 or 1 overrides). Shown from the start and whenever the screen
// is touched, hidden while a game controller is being used.
// D3_TOUCH_HLINE and VLINE: the editor's guide lines, across the window at y, or down it at x.
enum { D3_TOUCH_BUTTON, D3_TOUCH_STICK, D3_TOUCH_KNOB, D3_TOUCH_HLINE, D3_TOUCH_VLINE };
// What a control says, drawn by the renderer from its own list of the same order.
enum {
    D3_TOUCH_LABEL_NONE, D3_TOUCH_LABEL_A, D3_TOUCH_LABEL_B, D3_TOUCH_LABEL_X, D3_TOUCH_LABEL_Y,
    D3_TOUCH_LABEL_L, D3_TOUCH_LABEL_R, D3_TOUCH_LABEL_ZL, D3_TOUCH_LABEL_ZR, D3_TOUCH_LABEL_PLUS,
    D3_TOUCH_LABEL_MINUS, D3_TOUCH_LABEL_UP, D3_TOUCH_LABEL_DOWN, D3_TOUCH_LABEL_LEFT, D3_TOUCH_LABEL_RIGHT,
    D3_TOUCH_LABEL_EDIT, D3_TOUCH_LABEL_DONE, D3_TOUCH_LABEL_RESET, D3_TOUCH_LABEL_FADE,
    D3_TOUCH_LABEL_SENS1, D3_TOUCH_LABEL_SENS2, D3_TOUCH_LABEL_SENS3, D3_TOUCH_LABEL_SENS4, D3_TOUCH_LABEL_SENS5,
    D3_TOUCH_LABEL_DEAD1, D3_TOUCH_LABEL_DEAD2, D3_TOUCH_LABEL_DEAD3, D3_TOUCH_LABEL_DEAD4,
    D3_TOUCH_LABEL_UNDO,
    D3_TOUCH_LABELS
};
struct d3_touch_circle {
    float x, y;     // centre, as fractions of the window's width and height
    float r;        // radius, as a fraction of the window's height
    int label;      // D3_TOUCH_LABEL_*
    int pressed;
    int kind;       // D3_TOUCH_*
};
int d3_touch_enabled(void);
void d3_touch_pad(int connected, int used);                             // player one's controller; main thread
void d3_touch_finger(int type, long long id, float x, float y);         // an SDL finger event; main thread
void d3_touch_add(struct d3_pad_state * s);                             // main thread
// The circles to draw (none while hidden) and how opaque to draw them. Any thread.
int d3_touch_overlay(struct d3_touch_circle * out, int max, float * alpha);

#ifdef __cplusplus
}
#endif
