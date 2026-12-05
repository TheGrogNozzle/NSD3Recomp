// On-screen controls for touch screens (iOS, Android): a virtual Switch controller drawn over
// the game, for players without a controller. src/host/window.cpp feeds it the window's
// finger events and adds its state to player one's pad; the renderer draws it from
// d3_touch_overlay (src/gfx/metal/nvn_metal.mm).
//
// The default layout, in units of the screen's height (u) on a landscape screen W wide. The
// game's 16:9 picture leaves a black bar each side on a phone (about 0.2u), so the controls
// keep to those bars and the corners where they can, clear of the camera cut-out (the middle
// third of one side, about 0.1u deep) and of the HUD (health orb, potion and skills in the
// picture's bottom-left corner, the minimap in its bottom-right):
//   - the left stick, left middle, and a smaller right stick (the evade roll) in the bottom
//     right corner. A touch on a stick (or just around it) moves it by how far the finger is
//     from its centre, for as long as the finger stays down. A double tap holds its click;
//   - A, B, X, Y in a diamond on the right, as on a Switch controller (A on the right, larger);
//   - ZL above L in the left bar, ZR above R in the right bar;
//   - one row of small buttons along the bottom middle: -, the d-pad's four directions, +.
// Touches anywhere else do nothing. Several fingers at once work: each holds one control.
// Nothing moves with a touch.
//
// The player can change it: the small gear in the left bar's bottom corner starts editing. While
// editing, nothing goes to the game; every control can be dragged anywhere, and resized with
// a second finger (pinch) or the toolbar's - and +, which act on the last one touched. The
// toolbar also has Reset (the default layout), a fade button (how opaque the controls are)
// and Done, which locks the layout again and saves it in the save folder, touch_layout.cfg
// (positions as fractions of the screen, sizes of its height), read back at the next start.
//
// D3_TOUCH=0 turns them off, D3_TOUCH=1 on (they are on by default only on iOS and Android).
// D3_TOUCH_ALPHA=<0..1> sets how visible they are (default 0.6) until the layout sets it.
#include "window.h"

#include <SDL.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

namespace {

enum Anchor { kFromLeft, kFromRight, kFromMiddle };
struct Default {
    const char * name;  // in touch_layout.cfg
    int pad;            // D3_PAD_* (for a stick, its click)
    int label;          // D3_TOUCH_LABEL_*
    Anchor anchor;      // what x is measured from
    float x, y, r;      // in u
    int stick;          // -1 for a button, 0 the left stick, 1 the right
};

// The row sits clear of the bottom edge, where iOS keeps its home gesture.
const float kRowY = 0.875f, kRowR = 0.038f;
const Default kDefaults[] = {
    // A B X Y: an even diamond, A a little larger.
    {"a", D3_PAD_A, D3_TOUCH_LABEL_A, kFromRight, -0.175f, 0.56f, 0.068f, -1},
    {"b", D3_PAD_B, D3_TOUCH_LABEL_B, kFromRight, -0.29f, 0.675f, 0.056f, -1},
    {"x", D3_PAD_X, D3_TOUCH_LABEL_X, kFromRight, -0.29f, 0.445f, 0.056f, -1},
    {"y", D3_PAD_Y, D3_TOUCH_LABEL_Y, kFromRight, -0.405f, 0.56f, 0.056f, -1},
    // Shoulders, in the side bars.
    {"zl", D3_PAD_ZL, D3_TOUCH_LABEL_ZL, kFromLeft, 0.095f, 0.13f, 0.056f, -1},
    {"l", D3_PAD_L, D3_TOUCH_LABEL_L, kFromLeft, 0.095f, 0.285f, 0.056f, -1},
    {"zr", D3_PAD_ZR, D3_TOUCH_LABEL_ZR, kFromRight, -0.095f, 0.13f, 0.056f, -1},
    {"r", D3_PAD_R, D3_TOUCH_LABEL_R, kFromRight, -0.095f, 0.285f, 0.056f, -1},
    // The bottom row.
    {"minus", D3_PAD_MINUS, D3_TOUCH_LABEL_MINUS, kFromMiddle, -0.33f, kRowY, kRowR, -1},
    {"left", D3_PAD_LEFT, D3_TOUCH_LABEL_LEFT, kFromMiddle, -0.15f, kRowY, kRowR, -1},
    {"up", D3_PAD_UP, D3_TOUCH_LABEL_UP, kFromMiddle, -0.05f, kRowY, kRowR, -1},
    {"down", D3_PAD_DOWN, D3_TOUCH_LABEL_DOWN, kFromMiddle, 0.05f, kRowY, kRowR, -1},
    {"right", D3_PAD_RIGHT, D3_TOUCH_LABEL_RIGHT, kFromMiddle, 0.15f, kRowY, kRowR, -1},
    {"plus", D3_PAD_PLUS, D3_TOUCH_LABEL_PLUS, kFromMiddle, 0.33f, kRowY, kRowR, -1},
    // Sticks.
    {"lstick", D3_PAD_STICK_L, D3_TOUCH_LABEL_NONE, kFromLeft, 0.235f, 0.60f, 0.11f, 0},
    {"rstick", D3_PAD_STICK_R, D3_TOUCH_LABEL_NONE, kFromRight, -0.10f, 0.845f, 0.072f, 1},
};
const int kControls = sizeof kDefaults / sizeof kDefaults[0];

const int kGroupMax = 6;

// The controls that move together in the editor: 1 the bottom row, 2 A B X Y, 3 and 4 the
// shoulder pairs; 0 none.
int GroupOf(int i)
{
    static const char * const kGroups[][kGroupMax + 1] = {
        {"minus", "left", "up", "down", "right", "plus", nullptr},
        {"a", "b", "x", "y", nullptr},
        {"zl", "l", nullptr},
        {"zr", "r", nullptr},
    };
    for (int g = 0; g < 4; g++)
    {
        for (int k = 0; kGroups[g][k]; k++)
        {
            if (strcmp(kDefaults[i].name, kGroups[g][k]) == 0)
            {
                return g + 1;
            }
        }
    }
    return 0;
}

// The edit button, fixed in the left bar's bottom corner, and the toolbar shown while editing.
const float kGearX = 0.075f, kGearY = 0.925f, kGearR = 0.04f;
enum Tool { kToolReset, kToolUndo, kToolSmaller, kToolBigger, kToolFade, kToolSens, kToolDead, kToolDone, kTools };
const int kToolLabels[kTools] = {D3_TOUCH_LABEL_RESET, D3_TOUCH_LABEL_UNDO, D3_TOUCH_LABEL_MINUS, D3_TOUCH_LABEL_PLUS,
                                 D3_TOUCH_LABEL_FADE, D3_TOUCH_LABEL_SENS3, D3_TOUCH_LABEL_DEAD3,
                                 D3_TOUCH_LABEL_DONE};
// A strip along the top, between the shoulder buttons, narrowed to fit a squarer screen.
const float kToolR = 0.072f, kToolStep = 0.19f;
// Where the strip may sit, best first: if a control is moved under it, it goes to the next.
const float kToolYs[] = {0.10f, 0.40f, 0.90f};
float g_toolY = 0.10f;
const float kFades[] = {0.3f, 0.45f, 0.6f, 0.8f, 1.0f};

const float kStickGrab = 1.3f;      // a touch this many radii from a stick's centre takes it
// Each stick's feel, set in the editor ("Sens" and "Dead" with the stick selected). Sensitivity
// 1 to 5: how far the thumb goes for a full tilt (a fraction of the radius) and the response
// curve (above 1, finer near the centre). The dead zone 1 to 4: a fraction of the radius that
// gives no tilt. 3 and 3 are the controls as they were before these settings existed.
const int kSensLevels = 5, kDeadLevels = 4, kSensDefault = 3, kDeadDefault = 3;
const float kReach[kSensLevels] = {1.0f, 1.0f, 1.0f, 0.8f, 0.6f};
const float kCurve[kSensLevels] = {1.6f, 1.3f, 1.0f, 1.0f, 1.0f};
const float kDead[kDeadLevels] = {0.04f, 0.08f, 0.12f, 0.2f};
const Uint32 kDoubleTapMs = 300;
// The game's menus repeat a held d-pad direction after about a fifth of a second, and a tap
// on glass often lasts that long, so one tap moved two places. A d-pad button sends a short
// press (kTapMs) for a tap; held past kHoldMs it presses again and stays down, so holding
// still scrolls. Other buttons stay down for as long as they are touched. kHoldMs leaves room
// for a finger lift that the system reports a little late.
const Uint32 kTapMs = 80, kHoldMs = 700;
const float kMinR = 0.03f, kMaxR = 0.25f;
// Placing controls: a dragged control's centre snaps to another control's centre line, or to
// the screen's middle, when within kSnap (in u); a guide line shows it. A control in a group
// takes its group along unless it is held still for kDetachMs first.
const float kSnap = 0.018f, kStill = 0.012f;
const Uint32 kDetachMs = 450;

struct Control {
    float fx, fy;       // centre, as fractions of the screen's width and height
    float r;            // in u
};

enum Kind { kNone, kStick, kButton, kIgnored, kGear, kTool, kDrag, kPinch };
struct Finger {
    SDL_FingerID id;
    Kind kind;
    int pad;            // the button; for a stick or a control being edited, its index in kDefaults
    bool click;         // a stick held after a double tap
    float x, y;         // in u
    float ox, oy;       // kDrag: the control's centre less the finger
    int partner;        // kPinch: the dragging finger, in g_fingers
    float d0, r0;       // kPinch: the fingers' first distance and the control's size then
    Uint32 down;        // when it touched (SDL_GetTicks)
    bool group;         // kDrag: moving the control's group (the d-pad row, A B X Y, a shoulder pair)
    bool moved;         // kDrag: has moved since it touched
};
const int kFingers = 10;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;     // everything below
Finger g_fingers[kFingers];
float g_aspect = 16.0f / 9.0f;  // the window's width over its height
bool g_active;                  // shown and read
Uint32 g_lastStickDown[2];
Uint32 g_tapUntil[64];
int g_sens[2] = {kSensDefault, kSensDefault}, g_dead[2] = {kDeadDefault, kDeadDefault};  // each stick's, 1-based          // each pad button: held at least until then, so a quick tap is seen
Control g_layout[kControls];
bool g_loaded, g_custom;        // the layout read; changed from the default
float g_layoutAspect;           // the aspect the default layout was placed for
float g_alpha = -1;
bool g_editing;
int g_selected = -1;
bool g_selGroup;                // the selection is the selected control's whole group
float g_guideX = -1, g_guideY = -1;   // a snapped centre line while dragging (in u), -1 none
// The editor's Undo: the layout as it was before each change, newest last.
struct Snapshot
{
    Control layout[kControls];
    int sens[2], dead[2];
    float alpha;
    bool custom;
};
const int kUndoMax = 32;
Snapshot g_undo[kUndoMax];
int g_undoCount;

bool Selected(int i)
{
    return g_selected >= 0 && (i == g_selected || (g_selGroup && GroupOf(i) != 0 && GroupOf(i) == GroupOf(g_selected)));
}

int Enabled()
{
    static int on = -1;
    if (on < 0)
    {
        const char * env = getenv("D3_TOUCH");
#if defined(D3_IOS) || defined(__ANDROID__)
        on = env ? atoi(env) != 0 : 1;
#else
        on = env ? atoi(env) != 0 : 0;
#endif
    }
    return on;
}

std::string LayoutPath()
{
    const char * save = getenv("D3_SAVE_DIR");
    return std::string(save && *save ? save : ".") + "/touch_layout.cfg";
}

void PlaceDefaults()
{
    for (int i = 0; i < kControls; i++)
    {
        const Default & d = kDefaults[i];
        const float x = d.anchor == kFromLeft ? d.x : d.anchor == kFromRight ? g_aspect + d.x : g_aspect * 0.5f + d.x;
        g_layout[i] = {x / g_aspect, d.y, d.r};
    }
    g_layoutAspect = g_aspect;
}

void Load()
{
    g_loaded = true;
    if (g_alpha < 0)
    {
        const char * env = getenv("D3_TOUCH_ALPHA");
        g_alpha = env ? fminf(fmaxf(static_cast<float>(atof(env)), 0.0f), 1.0f) : 0.6f;
    }
    PlaceDefaults();
    FILE * f = fopen(LayoutPath().c_str(), "r");
    if (!f)
    {
        return;
    }
    char line[256], name[32];
    float a, b, c;
    while (fgets(line, sizeof line, f))
    {
        if (sscanf(line, "alpha %f", &a) == 1)
        {
            g_alpha = fminf(fmaxf(a, 0.1f), 1.0f);
            continue;
        }
        int level;
        if (sscanf(line, "sens %31s %d", name, &level) == 2 || sscanf(line, "dead %31s %d", name, &level) == 2)
        {
            const bool sens = line[0] == 's';
            for (int i = 0; i < kControls; i++)
            {
                const int st = kDefaults[i].stick;
                if (st >= 0 && strcmp(name, kDefaults[i].name) == 0)
                {
                    const int top = sens ? kSensLevels : kDeadLevels;
                    (sens ? g_sens : g_dead)[st] = level < 1 ? 1 : level > top ? top : level;
                }
            }
            continue;
        }
        if (sscanf(line, "%31s %f %f %f", name, &a, &b, &c) != 4)
        {
            continue;
        }
        for (int i = 0; i < kControls; i++)
        {
            if (strcmp(name, kDefaults[i].name) == 0)
            {
                g_layout[i] = {fminf(fmaxf(a, 0.0f), 1.0f), fminf(fmaxf(b, 0.0f), 1.0f), fminf(fmaxf(c, kMinR), kMaxR)};
                g_custom = true;
            }
        }
    }
    fclose(f);
    fprintf(stderr, "touch: layout from %s\n", LayoutPath().c_str());
}

void Save()
{
    // For the default layout, only the opacity.
    const std::string path = LayoutPath();
    FILE * f = fopen(path.c_str(), "w");
    if (!f)
    {
        fprintf(stderr, "touch: cannot write %s\n", path.c_str());
        return;
    }
    fprintf(f, "# On-screen controls (src/host/touch.cpp): name x y size; x and y as fractions of the\n"
               "# screen's width and height, size (radius) of its height; sens (1-5) and dead (1-4) a\n"
               "# stick's sensitivity and dead zone. Delete the file for the default.\n");
    fprintf(f, "alpha %.2f\n", g_alpha);
    // Each stick's sensitivity (1-5) and dead zone (1-4), when not the default.
    for (int i = 0; i < kControls; i++)
    {
        const int st = kDefaults[i].stick;
        if (st >= 0 && g_sens[st] != kSensDefault)
        {
            fprintf(f, "sens %s %d\n", kDefaults[i].name, g_sens[st]);
        }
        if (st >= 0 && g_dead[st] != kDeadDefault)
        {
            fprintf(f, "dead %s %d\n", kDefaults[i].name, g_dead[st]);
        }
    }
    if (g_custom)
    {
        for (int i = 0; i < kControls; i++)
        {
            fprintf(f, "%s %.4f %.4f %.4f\n", kDefaults[i].name, g_layout[i].fx, g_layout[i].fy, g_layout[i].r);
        }
    }
    fclose(f);
    fprintf(stderr, "touch: layout saved in %s\n", path.c_str());
}

// Under g_lock.
void Aspect()
{
    if (SDL_Window * w = static_cast<SDL_Window *>(d3_window_sdl()))
    {
        int width = 0, height = 0;
        SDL_GetWindowSize(w, &width, &height);
        if (width > 0 && height > 0)
        {
            // The game only runs in landscape, but iOS can report the window's size the
            // portrait way round for a moment (seen on a phone: the toolbar and edit button
            // were placed for a tall screen, and a drag then moved controls by the wrong
            // amount). The long side is always the width.
            if (width < height)
            {
                const int t = width;
                width = height;
                height = t;
            }
            g_aspect = static_cast<float>(width) / height;
        }
    }
    if (!g_loaded)
    {
        Load();
    }
    else if (!g_custom && g_layoutAspect != g_aspect)
    {
        PlaceDefaults();
    }
}

float CX(int i) { return g_layout[i].fx * g_aspect; }
float CY(int i) { return g_layout[i].fy; }
float ToolStep() { return fminf(kToolStep, (g_aspect - 0.5f) / (kTools - 1)); }
float ToolR() { return fminf(kToolR, ToolStep() * 0.42f); }
float ToolX(int t) { return g_aspect * 0.5f + (t - (kTools - 1) * 0.5f) * ToolStep(); }

// Puts the toolbar where it covers the fewest controls (not while one is being moved, so
// it never jumps under a finger).
void PlaceToolbar()
{
    for (const Finger & f : g_fingers)
    {
        if (f.kind == kDrag || f.kind == kPinch)
        {
            return;
        }
    }
    int best = -1;
    for (float y : kToolYs)
    {
        int covered = 0;
        for (int i = 0; i < kControls; i++)
        {
            for (int t = 0; t < kTools; t++)
            {
                if (hypotf(CX(i) - ToolX(t), CY(i) - y) < g_layout[i].r + ToolR())
                {
                    covered++;
                    break;
                }
            }
        }
        if (best < 0 || covered < best)
        {
            best = covered;
            g_toolY = y;
        }
    }
}

bool Within(float x, float y, float cx, float cy, float r, float * d2)
{
    const float dx = x - cx, dy = y - cy;
    *d2 = dx * dx + dy * dy;
    return *d2 <= r * r;
}

// Playing: the control under a point (in u): the nearest button whose (slightly enlarged)
// circle holds it, else a stick near it, else none.
Kind Hit(float x, float y, int * pad)
{
    float best = 1e9f, d2;
    if (Within(x, y, kGearX, kGearY, kGearR * 1.4f, &d2))
    {
        return kGear;
    }
    for (int i = 0; i < kControls; i++)
    {
        if (kDefaults[i].stick < 0 && Within(x, y, CX(i), CY(i), g_layout[i].r * 1.3f, &d2) && d2 < best)
        {
            best = d2;
            *pad = kDefaults[i].pad;
        }
    }
    if (best < 1e9f)
    {
        return kButton;
    }
    for (int i = 0; i < kControls; i++)
    {
        if (kDefaults[i].stick >= 0 && Within(x, y, CX(i), CY(i), g_layout[i].r * kStickGrab, &d2))
        {
            *pad = i;
            return kStick;
        }
    }
    return kIgnored;
}

// Editing: the control nearest a point, relative to its size, or -1.
int EditHit(float x, float y)
{
    int found = -1;
    float best = 1e9f, d2;
    for (int i = 0; i < kControls; i++)
    {
        const float r = g_layout[i].r * 1.3f;
        if (Within(x, y, CX(i), CY(i), r, &d2) && d2 / (r * r) < best)
        {
            best = d2 / (r * r);
            found = i;
        }
    }
    return found;
}

void Move(int i, float x, float y)
{
    const float r = g_layout[i].r;
    x = fminf(fmaxf(x, r * 0.5f), g_aspect - r * 0.5f);
    y = fminf(fmaxf(y, r * 0.5f), 1.0f - r * 0.5f);
    g_layout[i].fx = x / g_aspect;
    g_layout[i].fy = y;
    g_custom = true;
}

void Resize(int i, float r)
{
    g_layout[i].r = fminf(fmaxf(r, kMinR), kMaxR);
    g_custom = true;
}

// Grows or shrinks the selection by a factor: a group about its middle, its spacing with it.
void ResizeSelection(float factor)
{
    if (g_selected < 0)
    {
        return;
    }
    if (!g_selGroup || GroupOf(g_selected) == 0)
    {
        Resize(g_selected, g_layout[g_selected].r * factor);
        return;
    }
    for (int i = 0; i < kControls; i++)
    {
        if (Selected(i) && (g_layout[i].r * factor < kMinR || g_layout[i].r * factor > kMaxR))
        {
            return;   // one is at its limit: the group keeps its shape
        }
    }
    float cx = 0, cy = 0;
    int n = 0;
    for (int i = 0; i < kControls; i++)
    {
        if (Selected(i))
        {
            cx += CX(i);
            cy += CY(i);
            n++;
        }
    }
    cx /= n;
    cy /= n;
    for (int i = 0; i < kControls; i++)
    {
        if (Selected(i))
        {
            Resize(i, g_layout[i].r * factor);
            Move(i, cx + (CX(i) - cx) * factor, cy + (CY(i) - cy) * factor);
        }
    }
}

// Moves the selection so the selected control's centre is at (x, y): snapped to the centre
// lines of the controls that stay put and to the screen's middle, then kept off the edit
// button, which stays where it is.
void DragSelection(float x, float y)
{
    const int lead = g_selected;
    g_guideX = g_guideY = -1;
    float bestX = kSnap, bestY = kSnap;
    auto tryX = [&](float t) { if (fabsf(x - t) < bestX) { bestX = fabsf(x - t); g_guideX = t; } };
    auto tryY = [&](float t) { if (fabsf(y - t) < bestY) { bestY = fabsf(y - t); g_guideY = t; } };
    for (int i = 0; i < kControls; i++)
    {
        if (!Selected(i))
        {
            tryX(CX(i));
            tryY(CY(i));
        }
    }
    tryX(g_aspect * 0.5f);
    tryY(0.5f);
    if (g_guideX >= 0)
    {
        x = g_guideX;
    }
    if (g_guideY >= 0)
    {
        y = g_guideY;
    }
    float dx = x - CX(lead), dy = y - CY(lead);
    // Off the edit button: pushed straight away from it, as far as the nearest member needs.
    for (int i = 0; i < kControls; i++)
    {
        if (!Selected(i))
        {
            continue;
        }
        const float px = CX(i) + dx - kGearX, py = CY(i) + dy - kGearY;
        const float d = hypotf(px, py), need = g_layout[i].r + kGearR + 0.01f;
        if (d < need)
        {
            const float ux = d > 1e-4f ? px / d : 1.0f, uy = d > 1e-4f ? py / d : 0.0f;
            dx += ux * (need - d);
            dy += uy * (need - d);
        }
    }
    for (int i = 0; i < kControls; i++)
    {
        if (Selected(i))
        {
            Move(i, CX(i) + dx, CY(i) + dy);
        }
    }
}

void StartEditing(bool on)
{
    g_editing = on;
    g_selected = -1;
    g_undoCount = 0;   // Undo goes back as far as this visit to the editor
    for (Finger & f : g_fingers)
    {
        if (f.kind != kNone)
        {
            f.kind = kIgnored;   // nothing stays held, in the game or in the editor
        }
    }
    if (!on)
    {
        Save();
    }
    fprintf(stderr, "touch: %s\n", on ? "editing the layout" : "layout locked");
}

// The stick the Sens and Dead tools change: the selected one, else the left stick (which they
// then select, so its highlight shows which).
int ToolStick(bool select)
{
    if (g_selected >= 0 && kDefaults[g_selected].stick >= 0)
    {
        return kDefaults[g_selected].stick;
    }
    for (int i = 0; i < kControls; i++)
    {
        if (kDefaults[i].stick == 0)
        {
            if (select)
            {
                g_selected = i;
            }
            break;
        }
    }
    return 0;
}

int ToolLabel(int t)
{
    if (t == kToolSens)
    {
        return D3_TOUCH_LABEL_SENS1 + g_sens[ToolStick(false)] - 1;
    }
    if (t == kToolDead)
    {
        return D3_TOUCH_LABEL_DEAD1 + g_dead[ToolStick(false)] - 1;
    }
    return kToolLabels[t];
}

// Keeps the layout as it is now, for Undo, before a change.
void Remember()
{
    if (g_undoCount == kUndoMax)
    {
        memmove(g_undo, g_undo + 1, sizeof g_undo[0] * (kUndoMax - 1));
        g_undoCount--;
    }
    Snapshot & u = g_undo[g_undoCount++];
    memcpy(u.layout, g_layout, sizeof g_layout);
    memcpy(u.sens, g_sens, sizeof g_sens);
    memcpy(u.dead, g_dead, sizeof g_dead);
    u.alpha = g_alpha;
    u.custom = g_custom;
}

void Undo()
{
    if (g_undoCount == 0)
    {
        return;
    }
    const Snapshot & u = g_undo[--g_undoCount];
    memcpy(g_layout, u.layout, sizeof g_layout);
    memcpy(g_sens, u.sens, sizeof g_sens);
    memcpy(g_dead, u.dead, sizeof g_dead);
    g_alpha = u.alpha;
    g_custom = u.custom;
    g_layoutAspect = g_aspect;
}

void UseTool(int t)
{
    if (t == kToolUndo)
    {
        Undo();
        return;
    }
    if (t != kToolDone && (t != kToolSmaller && t != kToolBigger || g_selected >= 0))
    {
        Remember();
    }
    switch (t)
    {
    case kToolReset:
        g_custom = false;
        PlaceDefaults();
        g_selected = -1;
        for (int st = 0; st < 2; st++)
        {
            g_sens[st] = kSensDefault;
            g_dead[st] = kDeadDefault;
        }
        break;
    case kToolSens:
    {
        const int st = ToolStick(true);
        g_sens[st] = g_sens[st] % kSensLevels + 1;
        break;
    }
    case kToolDead:
    {
        const int st = ToolStick(true);
        g_dead[st] = g_dead[st] % kDeadLevels + 1;
        break;
    }
    case kToolSmaller:
    case kToolBigger:
        if (g_selected >= 0)
        {
            ResizeSelection(t == kToolBigger ? 1.1f : 1.0f / 1.1f);
        }
        break;
    case kToolFade:
    {
        int next = 0;
        for (int i = 0; i < 5; i++)
        {
            if (g_alpha >= kFades[i] - 0.01f)
            {
                next = (i + 1) % 5;
            }
        }
        g_alpha = kFades[next];
        break;
    }
    case kToolDone:
        StartEditing(false);
        break;
    }
}

void EditDown(Finger * f)
{
    float d2;
    for (int t = 0; t < kTools; t++)
    {
        if (Within(f->x, f->y, ToolX(t), g_toolY, ToolR() * 1.15f, &d2))
        {
            f->kind = kTool;
            UseTool(t);
            return;
        }
    }
    const int i = EditHit(f->x, f->y);
    if (i >= 0)
    {
        f->kind = kDrag;
        f->pad = i;
        f->ox = CX(i) - f->x;
        f->oy = CY(i) - f->y;
        f->group = GroupOf(i) != 0;
        f->moved = false;
        g_selected = i;
        g_selGroup = f->group;
        return;
    }
    // A second finger while one drags a control: pinching resizes it.
    for (int k = 0; k < kFingers; k++)
    {
        const Finger & other = g_fingers[k];
        if (&other != f && other.kind == kDrag)
        {
            f->kind = kPinch;
            f->partner = k;
            f->pad = other.pad;
            f->d0 = fmaxf(hypotf(f->x - other.x, f->y - other.y), 0.02f);
            f->r0 = g_layout[other.pad].r;
            Remember();
            f->moved = true;   // the pinch's size so far, below
            return;
        }
    }
    f->kind = kIgnored;
}

// A drag that has not moved yet: held still long enough, it lets go of its group.
void Detach(Finger & f)
{
    if (f.kind == kDrag && !f.moved && f.group && SDL_GetTicks() - f.down >= kDetachMs)
    {
        f.group = false;
        g_selGroup = false;
    }
}

void EditMotion(Finger * f)
{
    if (f->kind == kDrag)
    {
        Detach(*f);
        if (!f->moved && hypotf(CX(f->pad) - f->ox - f->x, CY(f->pad) - f->oy - f->y) < kStill)
        {
            return;   // not yet a drag: a tap selects, a hold detaches
        }
        if (!f->moved)
        {
            Remember();
        }
        f->moved = true;
        DragSelection(f->x + f->ox, f->y + f->oy);
    }
    for (Finger & p : g_fingers)
    {
        if (p.kind == kPinch)
        {
            const Finger & other = g_fingers[p.partner];
            if (other.kind != kDrag)
            {
                p.kind = kIgnored;
                continue;
            }
            const float want = fminf(fmaxf(p.r0 * hypotf(p.x - other.x, p.y - other.y) / p.d0, kMinR), kMaxR);
            ResizeSelection(want / g_layout[p.pad].r);
        }
    }
}

// A stick's deflection, -1..1 each way (y down), from a finger on it.
void Deflection(const Finger & f, float * dx, float * dy)
{
    const float r = g_layout[f.pad].r;
    const int st = kDefaults[f.pad].stick;
    *dx = (f.x - CX(f.pad)) / r;
    *dy = (f.y - CY(f.pad)) / r;
    const float len = sqrtf(*dx * *dx + *dy * *dy);
    if (len < kDead[g_dead[st] - 1] || len <= 0)
    {
        *dx = *dy = 0;
        return;
    }
    // The tilt: the distance over the reach, at most 1, through the curve.
    const float tilt = powf(fminf(len / kReach[g_sens[st] - 1], 1.0f), kCurve[g_sens[st] - 1]);
    *dx *= tilt / len;
    *dy *= tilt / len;
}

}  // namespace

extern "C" int d3_touch_enabled(void)
{
    return Enabled();
}

// Player one's game controller: whether one is connected and was used this frame. Using it
// hides the controls; they come back when the screen is touched, or when it is disconnected.
extern "C" void d3_touch_pad(int connected, int used)
{
    static int s_started, s_connected;
    pthread_mutex_lock(&g_lock);
    Aspect();   // the window's shape, as it is now (it turns with the device)
    if (!s_started)
    {
        s_started = 1;
        g_active = Enabled();
    }
    bool show = g_active;
    if (used)
    {
        show = false;
    }
    else if (s_connected && !connected)
    {
        show = Enabled();
    }
    s_connected = connected;
    if (show != g_active)
    {
        g_active = show;
        if (!show && g_editing)
        {
            StartEditing(false);
        }
        memset(g_fingers, 0, sizeof g_fingers);
        fprintf(stderr, "touch: on-screen controls %s\n", g_active ? "shown" : "hidden (a controller is being used)");
    }
    pthread_mutex_unlock(&g_lock);
}

extern "C" void d3_touch_finger(int type, long long id, float fx, float fy)
{
    if (!Enabled())
    {
        return;
    }
    pthread_mutex_lock(&g_lock);
    Aspect();
    const float x = fx * g_aspect, y = fy;
    if (!g_active && type == SDL_FINGERDOWN)
    {
        g_active = true;   // touching the screen brings them back
        fprintf(stderr, "touch: on-screen controls shown\n");
    }
    Finger * f = nullptr;
    for (Finger & each : g_fingers)
    {
        if (each.kind != kNone && each.id == static_cast<SDL_FingerID>(id))
        {
            f = &each;
        }
    }
    if (type == SDL_FINGERDOWN)
    {
        if (!f)
        {
            for (Finger & free : g_fingers)
            {
                if (free.kind == kNone)
                {
                    f = &free;
                    break;
                }
            }
        }
        if (f)
        {
            memset(f, 0, sizeof *f);
            f->id = static_cast<SDL_FingerID>(id);
            f->x = x;
            f->y = y;
            f->down = SDL_GetTicks();
            if (g_editing)
            {
                EditDown(f);
            }
            else
            {
                f->kind = Hit(x, y, &f->pad);
                if (f->kind == kButton)
                {
                    g_tapUntil[f->pad] = f->down + kTapMs;
                }
                if (f->kind == kGear)
                {
                    StartEditing(true);
                    f->kind = kIgnored;
                }
                else if (f->kind == kStick)
                {
                    const int s = kDefaults[f->pad].stick;
                    const Uint32 now = SDL_GetTicks();
                    f->click = g_lastStickDown[s] && now - g_lastStickDown[s] < kDoubleTapMs;
                    g_lastStickDown[s] = f->click ? 0 : now;
                }
            }
        }
    }
    else if (f && type == SDL_FINGERMOTION)
    {
        f->x = x;
        f->y = y;
        if (g_editing)
        {
            EditMotion(f);
        }
    }
    else if (f && type == SDL_FINGERUP)
    {
        f->kind = kNone;
        g_guideX = g_guideY = -1;
    }
    pthread_mutex_unlock(&g_lock);
}

// Adds the on-screen controls' buttons and sticks to a pad state. Main thread.
extern "C" void d3_touch_add(struct d3_pad_state * s)
{
    pthread_mutex_lock(&g_lock);
    if (g_active && !g_editing)
    {
        const Uint32 now = SDL_GetTicks();
        for (int b = 0; b < 64; b++)
        {
            if (g_tapUntil[b] && static_cast<int32_t>(g_tapUntil[b] - now) > 0)
            {
                s->buttons |= 1ull << b;
            }
        }
        for (const Finger & f : g_fingers)
        {
            if (f.kind == kButton)
            {
                const bool dpad = f.pad == D3_PAD_UP || f.pad == D3_PAD_DOWN || f.pad == D3_PAD_LEFT || f.pad == D3_PAD_RIGHT;
                const Uint32 held = now - f.down;
                if (!dpad || held < kTapMs || held >= kHoldMs)
                {
                    s->buttons |= 1ull << f.pad;
                }
            }
            else if (f.kind == kStick)
            {
                float dx, dy;
                Deflection(f, &dx, &dy);
                // Y up, as on the Switch.
                if (kDefaults[f.pad].stick == 1)
                {
                    s->rightX += static_cast<int32_t>(dx * 32767);
                    s->rightY -= static_cast<int32_t>(dy * 32767);
                }
                else
                {
                    s->leftX += static_cast<int32_t>(dx * 32767);
                    s->leftY -= static_cast<int32_t>(dy * 32767);
                }
                if (f.click)
                {
                    s->buttons |= 1ull << kDefaults[f.pad].pad;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
}

// The circles to draw, for the renderer: positions as fractions of the window's width (x) and
// height (y), radii as fractions of its height. None while the controls are not shown. Any thread.
extern "C" int d3_touch_overlay(struct d3_touch_circle * out, int max, float * alpha)
{
    int n = 0;
    pthread_mutex_lock(&g_lock);
    if (!g_loaded)
    {
        Aspect();
    }
    *alpha = g_editing ? fmaxf(g_alpha, 0.8f) : g_alpha;
    for (Finger & f : g_fingers)
    {
        Detach(f);   // a control held still lets go of its group, and shows it at once
    }
    if (!g_active || *alpha <= 0)
    {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    uint64_t held = 0;
    const Finger * stick[kControls] = {};
    for (const Finger & f : g_fingers)
    {
        if (f.kind == kButton)
        {
            held |= 1ull << f.pad;
        }
        else if (f.kind == kStick)
        {
            stick[f.pad] = &f;
        }
    }
    auto add = [&](float x, float y, float r, int label, int pressed, int kind) {
        if (n < max)
        {
            out[n].x = x / g_aspect;
            out[n].y = y;
            out[n].r = r;
            out[n].label = label;
            out[n].pressed = pressed;
            out[n].kind = kind;
            n++;
        }
    };
    for (int i = 0; i < kControls; i++)
    {
        const Default & d = kDefaults[i];
        const float x = CX(i), y = CY(i), r = g_layout[i].r;
        if (d.stick < 0)
        {
            add(x, y, r, d.label, g_editing ? Selected(i) : (held >> d.pad) & 1, D3_TOUCH_BUTTON);
            continue;
        }
        float dx = 0, dy = 0;
        if (stick[i] && !g_editing)
        {
            Deflection(*stick[i], &dx, &dy);
        }
        add(x, y, r, 0, g_editing ? Selected(i) : stick[i] != nullptr, D3_TOUCH_STICK);
        add(x + dx * r * 0.6f, y + dy * r * 0.6f, r * 0.42f, 0, stick[i] != nullptr, D3_TOUCH_KNOB);
    }
    // The edit button, also while editing: its spot stays clear of the controls.
    add(kGearX, kGearY, kGearR, D3_TOUCH_LABEL_EDIT, 0, D3_TOUCH_BUTTON);
    if (g_editing)
    {
        PlaceToolbar();
        for (int t = 0; t < kTools; t++)
        {
            add(ToolX(t), g_toolY, ToolR(), ToolLabel(t), t == kToolDone, D3_TOUCH_BUTTON);
        }
        if (g_guideX >= 0)
        {
            add(g_guideX, 0, 0, 0, 0, D3_TOUCH_VLINE);
        }
        if (g_guideY >= 0)
        {
            add(0, g_guideY, 0, 0, 0, D3_TOUCH_HLINE);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}
