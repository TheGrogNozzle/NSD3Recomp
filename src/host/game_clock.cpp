// The client's clock above 60 frames a second (issue 247), and the frame log's "clock:" line.
#include "host/game_clock.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <atomic>
#include <mutex>

// Once a frame, before the client updates, the game smooths the time it gives the client
// (sSmoothGameClockTime in X/Common/Game.cpp): each frame moves the clock on by a running
// average of the frame time instead of the time that passed. It was made for the consoles'
// 60 (or 30) frames a second: it starts at a 60th of a second and only lets go of the
// average when a frame is over 50 ms. Much faster than that, a hitch of 10 to 50 ms (loading
// a scene, a busy rift) lifts the average to several frames' worth: the clock then races
// ahead of real time, stops still until real time catches up (keeping the big average),
// races ahead again, and so on for many frames, longer the faster the frame rate. The game
// looks to speed up and slow down after every hitch.
//
// Above about 75 frames a second the frames are short and even enough (the renderer paces
// them to the microsecond, src/gfx/null/nvn_null.cpp) that the time itself is used, as on
// PC. At about 60 or slower the game's own smoothing is kept, as it always was. The clock
// never goes back when it changes from one to the other.
// D3_CLOCK_SMOOTH=1 when starting the game always smooths (as before), 0 never does.

namespace {

const double kFastBelow = 38;   // game clock ticks (3000 a second) a frame: about 79 a second
const double kSlowAbove = 42;   // about 71 a second; between the two the last choice stands

struct Window
{
    unsigned frames = 0;
    unsigned raw = 0;           // frames that used the time itself
    unsigned held = 0;          // frames the clock did not move
    unsigned ahead = 0;         // frames the smoothed clock was ahead of real time
    double furthestAhead = 0;   // ms
    double furthestBehind = 0;  // ms
    unsigned ticks = 0;         // client ticks
    unsigned catchingUp = 0;    // ticks the predicted server time moved faster than one a tick
    double largestGap = 0;      // ticks between the server's time and the predicted one
};

std::mutex & g_lock = *new std::mutex;
Window g_window;

int Forced()
{
    static const int forced = [] {
        const char * env = getenv("D3_CLOCK_SMOOTH");
        return env && *env ? (atoi(env) != 0 ? 1 : 0) : -1;
    }();
    return forced;
}

} // namespace

extern "C" unsigned long long d3_game_clock(unsigned long long now, unsigned long long smoothed)
{
    static bool started = false;
    static unsigned long long lastNow = 0, lastOut = 0;
    static double average = 50;     // ticks a frame
    static bool fast = false;

    if (started)
    {
        const long long step = (long long)(now - lastNow);
        if (step > 0 && step < 3000)
        {
            average = average * 0.9 + step * 0.1;
        }
    }
    const int forced = Forced();
    if (forced >= 0)
    {
        fast = forced == 0;
    }
    else if (average < kFastBelow)
    {
        fast = true;
    }
    else if (average > kSlowAbove)
    {
        fast = false;
    }
    unsigned long long out = fast ? now : smoothed;
    // The game's clock is 32 bits: compare by difference so its wrap (16 days) is no jump.
    if (started && (int)(unsigned)(out - lastOut) < 0)
    {
        out = lastOut;
    }
    {
        std::lock_guard<std::mutex> hold(g_lock);
        Window & w = g_window;
        w.frames++;
        w.raw += fast;
        w.held += started && out == lastOut;
        const double gap = (double)(int)(unsigned)(smoothed - now) / 3.0;   // ms the smoothing is ahead
        if (gap > 0)
        {
            w.ahead++;
            w.furthestAhead = gap > w.furthestAhead ? gap : w.furthestAhead;
        }
        else if (-gap > w.furthestBehind)
        {
            w.furthestBehind = -gap;
        }
    }
    started = true;
    lastNow = now;
    lastOut = out;
    return out;
}

extern "C" void d3_game_clock_check(float error, unsigned ticks)
{
    if (ticks == 0)
    {
        return;
    }
    // sClientCheckClock (X/Client/CGame.cpp) moves the predicted server time on by up to 3
    // more ticks a tick while it is off by 0.01 to 90 ticks a tick.
    const float size = fabsf(error);
    std::lock_guard<std::mutex> hold(g_lock);
    Window & w = g_window;
    w.ticks += ticks;
    if (size >= 0.5f * ticks && size <= 90.0f * ticks)
    {
        w.catchingUp += ticks;
    }
    w.largestGap = size > w.largestGap ? size : w.largestGap;
}

extern "C" int d3_game_clock_line(char * out, unsigned long size)
{
    Window w;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        w = g_window;
        g_window = Window();
    }
    if (w.frames == 0 || size == 0)
    {
        return 0;
    }
    snprintf(out, size,
             "clock: %s on %u of %u frames; smoothed clock ahead on %u (up to %.1f ms), behind up to %.1f ms; "
             "held still %u; %u client ticks, predicted server time catching up on %u (gap up to %.1f ticks)",
             Forced() == 1 ? "smoothing (D3_CLOCK_SMOOTH=1)" : "time itself", w.raw, w.frames, w.ahead,
             w.furthestAhead, w.furthestBehind, w.held, w.ticks, w.catchingUp, w.largestGap);
    return 1;
}
