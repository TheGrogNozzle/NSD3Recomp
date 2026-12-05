// On-screen controls for touch screens (iOS, Android): a virtual Switch controller drawn over
// the game, for players without a controller. src/host/window.cpp feeds it the window's
// finger events and adds its state to player one's pad; the renderer draws it from
// d3_touch_overlay (src/gfx/metal/nvn_metal.mm).
//
// One fixed layout, the same whatever is touched, in units of the screen's height (u) on a
// landscape screen W wide. The game's 16:9 picture leaves a black bar each side on a phone
// (about 0.2u), so the controls keep to those bars and the corners where they can, clear of
// the camera cut-out (the middle third of one side, about 0.1u deep) and of the HUD (health
// orb, potion and skills in the picture's bottom-left corner, the minimap in its bottom-right):
//   - the left stick, left middle, and a smaller right stick (the evade roll) in the bottom
//     right corner. A touch on a stick (or just around it) moves it by how far the finger is
//     from its centre, for as long as the finger stays down. A double tap holds its click;
//   - A, B, X, Y in a diamond on the right, as on a Switch controller (A on the right, larger);
//   - ZL above L in the left bar, ZR above R in the right bar;
//   - one row of small buttons along the bottom middle: -, the d-pad's four directions, +.
// Touches anywhere else do nothing. Several fingers at once work: each holds one control.
//
// D3_TOUCH=0 turns them off, D3_TOUCH=1 on (they are on by default only on iOS and Android).
// D3_TOUCH_ALPHA=<0..1> sets how visible they are (default 0.6).
#include "window.h"

#include <SDL.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

struct Button {
    int pad;            // D3_PAD_*
    float x, y;         // centre: x from the left (or, negative, from the right) and y from the top, in u
    float r;            // radius, in u
    int label;          // D3_TOUCH_LABEL_*
};

// The bottom row: x is from the middle of the screen.
const float kRowY = 0.935f, kRowR = 0.038f;

const Button kButtons[] = {
    // A B X Y: an even diamond, A a little larger.
    {D3_PAD_A, -0.175f, 0.56f, 0.068f, D3_TOUCH_LABEL_A},
    {D3_PAD_B, -0.29f, 0.675f, 0.056f, D3_TOUCH_LABEL_B},
    {D3_PAD_X, -0.29f, 0.445f, 0.056f, D3_TOUCH_LABEL_X},
    {D3_PAD_Y, -0.405f, 0.56f, 0.056f, D3_TOUCH_LABEL_Y},
    // Shoulders, in the side bars.
    {D3_PAD_ZL, 0.095f, 0.13f, 0.056f, D3_TOUCH_LABEL_ZL},
    {D3_PAD_L, 0.095f, 0.285f, 0.056f, D3_TOUCH_LABEL_L},
    {D3_PAD_ZR, -0.095f, 0.13f, 0.056f, D3_TOUCH_LABEL_ZR},
    {D3_PAD_R, -0.095f, 0.285f, 0.056f, D3_TOUCH_LABEL_R},
};
const Button kRow[] = {
    {D3_PAD_MINUS, -0.33f, kRowY, kRowR, D3_TOUCH_LABEL_MINUS},
    {D3_PAD_LEFT, -0.15f, kRowY, kRowR, D3_TOUCH_LABEL_LEFT},
    {D3_PAD_UP, -0.05f, kRowY, kRowR, D3_TOUCH_LABEL_UP},
    {D3_PAD_DOWN, 0.05f, kRowY, kRowR, D3_TOUCH_LABEL_DOWN},
    {D3_PAD_RIGHT, 0.15f, kRowY, kRowR, D3_TOUCH_LABEL_RIGHT},
    {D3_PAD_PLUS, 0.33f, kRowY, kRowR, D3_TOUCH_LABEL_PLUS},
};

struct Stick {
    float x, y, r;      // x as for buttons
    int click;          // D3_PAD_STICK_*
    bool right;
};
const Stick kSticks[] = {
    {0.235f, 0.60f, 0.11f, D3_PAD_STICK_L, false},
    {-0.10f, 0.845f, 0.072f, D3_PAD_STICK_R, true},
};
const float kStickGrab = 1.3f;      // a touch this many radii from a stick's centre takes it
const float kDeadZone = 0.12f;      // of the radius
const Uint32 kDoubleTapMs = 300;

enum Kind { kNone, kStick, kButton, kIgnored };
struct Finger {
    SDL_FingerID id;
    Kind kind;
    int pad;            // the button, or for a stick its index in kSticks
    bool click;         // a stick held after a double tap
    float x, y;         // in u
};
const int kFingers = 10;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
Finger g_fingers[kFingers];     // under g_lock
float g_aspect = 16.0f / 9.0f;  // the window's width over its height
bool g_active;                  // shown and read; under g_lock
Uint32 g_lastStickDown[2];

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

float SideX(float x) { return x < 0 ? g_aspect + x : x; }
float RowX(float x) { return g_aspect * 0.5f + x; }

// The control under a point (in u): the nearest button whose (slightly enlarged) circle holds
// it, else a stick near it, else none.
Kind Hit(float x, float y, int * pad)
{
    float best = 1e9f;
    auto consider = [&](float bx, float by, float r, int p) {
        const float dx = x - bx, dy = y - by, d = dx * dx + dy * dy, grab = r * 1.3f;
        if (d <= grab * grab && d < best)
        {
            best = d;
            *pad = p;
        }
    };
    for (const Button & b : kButtons)
    {
        consider(SideX(b.x), b.y, b.r, b.pad);
    }
    for (const Button & b : kRow)
    {
        consider(RowX(b.x), b.y, b.r, b.pad);
    }
    if (best < 1e9f)
    {
        return kButton;
    }
    for (int i = 0; i < 2; i++)
    {
        const Stick & s = kSticks[i];
        const float dx = x - SideX(s.x), dy = y - s.y, grab = s.r * kStickGrab;
        if (dx * dx + dy * dy <= grab * grab)
        {
            *pad = i;
            return kStick;
        }
    }
    return kIgnored;
}

Finger * Find(SDL_FingerID id)
{
    for (Finger & f : g_fingers)
    {
        if (f.kind != kNone && f.id == id)
        {
            return &f;
        }
    }
    return nullptr;
}

void Aspect()
{
    if (SDL_Window * w = static_cast<SDL_Window *>(d3_window_sdl()))
    {
        int width = 0, height = 0;
        SDL_GetWindowSize(w, &width, &height);
        if (width > 0 && height > 0)
        {
            g_aspect = static_cast<float>(width) / height;
        }
    }
}

// A stick's deflection, -1..1 each way (y down), from a finger on it.
void Deflection(const Finger & f, float * dx, float * dy)
{
    const Stick & s = kSticks[f.pad];
    *dx = (f.x - SideX(s.x)) / s.r;
    *dy = (f.y - s.y) / s.r;
    const float len = sqrtf(*dx * *dx + *dy * *dy);
    if (len < kDeadZone)
    {
        *dx = *dy = 0;
    }
    else if (len > 1.0f)
    {
        *dx /= len;
        *dy /= len;
    }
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
    Aspect();   // the window's shape, as it is now (it turns with the device)
    pthread_mutex_lock(&g_lock);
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
    Aspect();
    const float x = fx * g_aspect, y = fy;
    pthread_mutex_lock(&g_lock);
    if (!g_active && type == SDL_FINGERDOWN)
    {
        g_active = true;   // touching the screen brings them back
        fprintf(stderr, "touch: on-screen controls shown\n");
    }
    Finger * f = Find(static_cast<SDL_FingerID>(id));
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
            f->kind = Hit(x, y, &f->pad);
            f->x = x;
            f->y = y;
            if (f->kind == kStick)
            {
                const Uint32 now = SDL_GetTicks();
                f->click = g_lastStickDown[f->pad] && now - g_lastStickDown[f->pad] < kDoubleTapMs;
                g_lastStickDown[f->pad] = f->click ? 0 : now;
            }
        }
    }
    else if (f && type == SDL_FINGERMOTION)
    {
        f->x = x;
        f->y = y;
    }
    else if (f && type == SDL_FINGERUP)
    {
        f->kind = kNone;
    }
    pthread_mutex_unlock(&g_lock);
}

// Adds the on-screen controls' buttons and sticks to a pad state. Main thread.
extern "C" void d3_touch_add(struct d3_pad_state * s)
{
    pthread_mutex_lock(&g_lock);
    if (g_active)
    {
        for (const Finger & f : g_fingers)
        {
            if (f.kind == kButton)
            {
                s->buttons |= 1ull << f.pad;
            }
            else if (f.kind == kStick)
            {
                float dx, dy;
                Deflection(f, &dx, &dy);
                // Y up, as on the Switch.
                if (kSticks[f.pad].right)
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
                    s->buttons |= 1ull << kSticks[f.pad].click;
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
    static float s_alpha = -1;
    if (s_alpha < 0)
    {
        const char * env = getenv("D3_TOUCH_ALPHA");
        s_alpha = env ? fminf(fmaxf(static_cast<float>(atof(env)), 0.0f), 1.0f) : 0.6f;
    }
    *alpha = s_alpha;
    int n = 0;
    pthread_mutex_lock(&g_lock);
    if (!g_active || s_alpha <= 0)
    {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    uint64_t held = 0;
    const Finger * stick[2] = {};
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
    for (const Button & b : kButtons)
    {
        add(SideX(b.x), b.y, b.r, b.label, (held >> b.pad) & 1, D3_TOUCH_BUTTON);
    }
    for (const Button & b : kRow)
    {
        add(RowX(b.x), b.y, b.r, b.label, (held >> b.pad) & 1, D3_TOUCH_BUTTON);
    }
    for (int i = 0; i < 2; i++)
    {
        const Stick & s = kSticks[i];
        const float sx = SideX(s.x);
        float dx = 0, dy = 0;
        if (stick[i])
        {
            Deflection(*stick[i], &dx, &dy);
        }
        add(sx, s.y, s.r, 0, stick[i] != nullptr, D3_TOUCH_STICK);
        add(sx + dx * s.r * 0.6f, s.y + dy * s.r * 0.6f, s.r * 0.42f, 0, stick[i] != nullptr, D3_TOUCH_KNOB);
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}
