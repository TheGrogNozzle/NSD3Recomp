// On-screen controls for touch screens (iOS, Android): a virtual Switch controller drawn over
// the game, for players without a controller. src/host/window.cpp feeds it the window's
// finger events and adds its state to player one's pad while no game controller is connected;
// the renderer draws it from d3_touch_overlay (src/gfx/metal/nvn_metal.mm).
//
// Layout, in units of the screen's height (u), for a landscape screen W wide:
//   - the left part of the screen is the left stick: put a finger down anywhere there and drag;
//     the stick is centred where the finger landed. A quick tap there without dragging presses A,
//     so menus can be passed by tapping;
//   - A, B, X and Y in a diamond at the bottom right, as on a Switch controller (A on the right);
//   - R and ZR above them, L and ZL above the stick; + (menu) top right, - (map) top left;
//   - a small d-pad right of the stick, low in the middle, for menus;
//   - anywhere else (the middle and right of the screen, off the buttons) holds A.
// Several fingers at once work: each touches one control.
//
// D3_TOUCH=0 turns them off, D3_TOUCH=1 on (they are on by default only on iOS and Android).
// D3_TOUCH_ALPHA=<0..1> sets how visible they are (default 0.5).
#include "window.h"

#include <SDL.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Glyph numbers in the renderer's touch font (kTouchGlyphs): "ABXYLRZ+-^v<>".
enum { G_A, G_B, G_X, G_Y, G_L, G_R, G_Z, G_PLUS, G_MINUS, G_UP, G_DOWN, G_LEFT, G_RIGHT };
constexpr int Label(int a) { return a + 1; }
constexpr int Label(int a, int b) { return (a + 1) | ((b + 1) << 8); }

struct Button {
    int pad;            // D3_PAD_*
    float x, y;         // centre: x from the left (or, negative, from the right) and y from the top, in u
    float r;            // radius, in u
    int label;
};

const Button kButtons[] = {
    {D3_PAD_A, -0.16f, 0.70f, 0.095f, Label(G_A)},
    {D3_PAD_B, -0.33f, 0.86f, 0.095f, Label(G_B)},
    {D3_PAD_X, -0.33f, 0.54f, 0.095f, Label(G_X)},
    {D3_PAD_Y, -0.50f, 0.70f, 0.095f, Label(G_Y)},
    {D3_PAD_R, -0.38f, 0.31f, 0.075f, Label(G_R)},
    {D3_PAD_ZR, -0.17f, 0.31f, 0.075f, Label(G_Z, G_R)},
    {D3_PAD_ZL, 0.17f, 0.31f, 0.075f, Label(G_Z, G_L)},
    {D3_PAD_L, 0.38f, 0.31f, 0.075f, Label(G_L)},
    {D3_PAD_PLUS, -0.09f, 0.09f, 0.06f, Label(G_PLUS)},
    {D3_PAD_MINUS, 0.09f, 0.09f, 0.06f, Label(G_MINUS)},
};
// The d-pad, right of the stick's area.
const float kDpadX = 1.08f, kDpadY = 0.80f, kDpadStep = 0.08f, kDpadR = 0.045f;
const Button kDpad[] = {
    {D3_PAD_UP, 0.0f, -1.0f, kDpadR, Label(G_UP)},
    {D3_PAD_DOWN, 0.0f, 1.0f, kDpadR, Label(G_DOWN)},
    {D3_PAD_LEFT, -1.0f, 0.0f, kDpadR, Label(G_LEFT)},
    {D3_PAD_RIGHT, 1.0f, 0.0f, kDpadR, Label(G_RIGHT)},
};
const float kStickX = 0.34f, kStickY = 0.70f, kStickR = 0.17f;   // where the stick is drawn at rest
const float kStickAreaRight = 0.42f;    // fraction of the width the stick's area covers (below the shoulders)
const float kStickAreaTop = 0.40f;      // in u
const Uint32 kTapMs = 250;              // a stick touch this short, hardly moved, is an A tap
const int kTapHoldMs = 120;

enum Kind { kNone, kStick, kButton, kAnywhereA };
struct Finger {
    SDL_FingerID id;
    Kind kind;
    int pad;
    float x0, y0, x, y;     // in u
    Uint32 downAt;
    bool moved;
};
const int kFingers = 10;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
Finger g_fingers[kFingers];     // under g_lock
float g_aspect = 16.0f / 9.0f;  // the window's width over its height
bool g_active;                  // shown and read (no game controller); under g_lock
Uint32 g_tapAUntil;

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

float X(const Button & b) { return b.x < 0 ? g_aspect + b.x : b.x; }

void DpadCentre(float * x, float * y)
{
    *x = kDpadX;
    *y = kDpadY;
}

// The control under a point (in u), or kNone.
Kind Hit(float x, float y, int * pad)
{
    for (const Button & b : kButtons)
    {
        const float dx = x - X(b), dy = y - b.y, r = b.r * 1.25f;
        if (dx * dx + dy * dy <= r * r)
        {
            *pad = b.pad;
            return kButton;
        }
    }
    float cx, cy;
    DpadCentre(&cx, &cy);
    for (const Button & b : kDpad)
    {
        const float dx = x - (cx + b.x * kDpadStep), dy = y - (cy + b.y * kDpadStep), r = kDpadR * 1.3f;
        if (dx * dx + dy * dy <= r * r)
        {
            *pad = b.pad;
            return kButton;
        }
    }
    if (x < g_aspect * kStickAreaRight && y > kStickAreaTop)
    {
        return kStick;
    }
    *pad = D3_PAD_A;
    return kAnywhereA;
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
            f->x0 = f->x = x;
            f->y0 = f->y = y;
            f->downAt = SDL_GetTicks();
        }
    }
    else if (f && type == SDL_FINGERMOTION)
    {
        f->x = x;
        f->y = y;
        if (fabsf(x - f->x0) > 0.03f || fabsf(y - f->y0) > 0.03f)
        {
            f->moved = true;
        }
    }
    else if (f && type == SDL_FINGERUP)
    {
        if (f->kind == kStick && !f->moved && SDL_GetTicks() - f->downAt < kTapMs)
        {
            g_tapAUntil = SDL_GetTicks() + kTapHoldMs;
        }
        f->kind = kNone;
    }
    pthread_mutex_unlock(&g_lock);
}

// Adds the on-screen controls' buttons and stick to a pad state. Main thread.
extern "C" void d3_touch_add(struct d3_pad_state * s)
{
    pthread_mutex_lock(&g_lock);
    if (g_active)
    {
        for (const Finger & f : g_fingers)
        {
            if (f.kind == kButton || f.kind == kAnywhereA)
            {
                s->buttons |= 1ull << f.pad;
            }
            else if (f.kind == kStick)
            {
                float dx = (f.x - f.x0) / kStickR, dy = (f.y - f.y0) / kStickR;
                const float len = sqrtf(dx * dx + dy * dy);
                if (len > 1.0f)
                {
                    dx /= len;
                    dy /= len;
                }
                // Y up, as on the Switch.
                s->leftX += static_cast<int32_t>(dx * 32767);
                s->leftY -= static_cast<int32_t>(dy * 32767);
            }
        }
        if (g_tapAUntil && !SDL_TICKS_PASSED(SDL_GetTicks(), g_tapAUntil))
        {
            s->buttons |= 1ull << D3_PAD_A;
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
        s_alpha = env ? fminf(fmaxf(static_cast<float>(atof(env)), 0.0f), 1.0f) : 0.5f;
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
    const Finger * stick = nullptr;
    for (const Finger & f : g_fingers)
    {
        if (f.kind == kButton)
        {
            held |= 1ull << f.pad;
        }
        else if (f.kind == kStick)
        {
            stick = &f;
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
        add(X(b), b.y, b.r, b.label, (held >> b.pad) & 1, D3_TOUCH_BUTTON);
    }
    float cx, cy;
    DpadCentre(&cx, &cy);
    for (const Button & b : kDpad)
    {
        add(cx + b.x * kDpadStep, cy + b.y * kDpadStep, b.r, b.label, (held >> b.pad) & 1, D3_TOUCH_BUTTON);
    }
    float sx = kStickX, sy = kStickY, kx = kStickX, ky = kStickY;
    if (stick)
    {
        sx = stick->x0;
        sy = stick->y0;
        float dx = stick->x - sx, dy = stick->y - sy;
        const float len = sqrtf(dx * dx + dy * dy);
        if (len > kStickR)
        {
            dx *= kStickR / len;
            dy *= kStickR / len;
        }
        kx = sx + dx;
        ky = sy + dy;
    }
    add(sx, sy, kStickR, 0, stick != nullptr, D3_TOUCH_STICK);
    add(kx, ky, kStickR * 0.45f, 0, stick != nullptr, D3_TOUCH_KNOB);
    pthread_mutex_unlock(&g_lock);
    return n;
}
