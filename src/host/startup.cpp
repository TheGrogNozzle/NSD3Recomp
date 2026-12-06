// What the game does while it starts, and keeping the window alive meanwhile (startup.h).
#include "host/startup.h"
#include "host/window.h"
#include "compat/d3_mod_settings.h"

#include <SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#if defined(_WIN32)
#include <windows.h>
#elif !defined(__APPLE__)
#include <sys/syscall.h>
#endif

#include <atomic>
#include <chrono>

// The renderer's loading screen (src/gfx/vulkan/nvn_vulkan.cpp); the other renderers'
// do nothing.
extern "C" void d3_loading_frame(double seconds);

namespace {

using Clock = std::chrono::steady_clock;
const Clock::time_point g_start = Clock::now();   // static initialisation, close enough to the start

#ifdef _WIN32
const DWORD g_mainThreadId = GetCurrentThreadId();  // static initialisation runs on the main thread
#endif
}  // namespace
#ifdef __ANDROID__
extern "C" long d3_android_main_thread;   // SDL's thread, which runs the game (src/host/android.cpp)
#endif
namespace {

bool MainThread()
{
#if defined(__APPLE__)
    return pthread_main_np() != 0;
#elif defined(_WIN32)
    return GetCurrentThreadId() == g_mainThreadId;
#elif defined(__ANDROID__)
    return syscall(SYS_gettid) == d3_android_main_thread;
#else
    return syscall(SYS_gettid) == getpid();
#endif
}

struct Counter {
    std::atomic<long long> count{0}, micros{0}, bytes{0};
};
Counter g_counters[D3_STARTUP_COUNTERS];

std::atomic<long long> g_lastPumpMicros{0};     // when the window's messages were last handled
std::atomic<long long> g_firstFrameMicros{-1};
std::atomic<long long> g_keepalives{0};
std::atomic<bool> g_begun{false};

long long NowMicros()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - g_start).count();
}

struct Snapshot {
    long long count[D3_STARTUP_COUNTERS], micros[D3_STARTUP_COUNTERS], bytes[D3_STARTUP_COUNTERS];
    long long keepalives;
};

Snapshot Take()
{
    Snapshot s;
    for (int i = 0; i < D3_STARTUP_COUNTERS; i++)
    {
        s.count[i] = g_counters[i].count.load();
        s.micros[i] = g_counters[i].micros.load();
        s.bytes[i] = g_counters[i].bytes.load();
    }
    s.keepalives = g_keepalives.load();
    return s;
}

// "files 120 opened in 0.9 s, 85.3 MB read in 0.3 s; shaders 40 in 0.3 s; pipelines 12 in 2.1 s"
void Describe(const Snapshot & now, const Snapshot & before, char * out, size_t size)
{
    auto n = [&](int c) { return now.count[c] - before.count[c]; };
    auto s = [&](int c) { return (now.micros[c] - before.micros[c]) / 1e6; };
    snprintf(out, size, "files %lld opened in %.1f s, %.1f MB read in %.1f s; shaders %lld in %.1f s; pipelines %lld in %.1f s",
             n(D3_STARTUP_OPENS), s(D3_STARTUP_OPENS), (now.bytes[D3_STARTUP_READS] - before.bytes[D3_STARTUP_READS]) / 1e6,
             s(D3_STARTUP_READS), n(D3_STARTUP_SHADERS), s(D3_STARTUP_SHADERS), n(D3_STARTUP_PIPELINES),
             s(D3_STARTUP_PIPELINES));
}

// Logs each stretch of 2 seconds or more in which the main thread did not handle the
// window's messages, with the work counted meanwhile, every 5 seconds while it lasts
// and once when it ends.
void * Watchdog(void *)
{
    long long stallFrom = -1, reported = 0;
    Snapshot atStall = {};
    for (;;)
    {
        usleep(250000);
        const long long now = NowMicros(), last = g_lastPumpMicros.load();
        const long long gap = now - last;
        char work[256];
        // Before the first frame, what has been done so far, every 5 seconds.
        static long long progressAt = 5000000;
        if (g_firstFrameMicros.load() < 0 && now >= progressAt)
        {
            progressAt += 5000000;
            Snapshot none = {};
            Describe(Take(), none, work, sizeof work);
            fprintf(stderr, "startup: %.1fs: still starting (%s)\n", now / 1e6, work);
        }
        if (gap >= 2000000)
        {
            if (stallFrom != last)
            {
                stallFrom = last;
                reported = 0;
                atStall = Take();
            }
            if (gap - reported >= (reported ? 5000000 : 2000000))
            {
                reported = gap;
                Describe(Take(), atStall, work, sizeof work);
                fprintf(stderr, "startup: %.1fs: the window's messages not handled for %.1f s (%s)\n", now / 1e6,
                        gap / 1e6, work);
            }
        }
        else if (stallFrom >= 0 && last != stallFrom)
        {
            Describe(Take(), atStall, work, sizeof work);
            fprintf(stderr, "startup: %.1fs: the window's messages handled again after %.1f s (%s)\n", last / 1e6,
                    (last - stallFrom) / 1e6, work);
            stallFrom = -1;
        }
    }
    return nullptr;
}

}  // namespace

extern "C" void d3_startup_begin(void)
{
    if (g_begun.exchange(true))
    {
        return;
    }
    g_lastPumpMicros = NowMicros();
    pthread_t thread;
    if (pthread_create(&thread, nullptr, Watchdog, nullptr) == 0)
    {
        pthread_detach(thread);
    }
}

extern "C" double d3_startup_seconds(void)
{
    return NowMicros() / 1e6;
}

extern "C" void d3_startup_mark(const char * what)
{
    if (g_firstFrameMicros.load() < 0)
    {
        fprintf(stderr, "startup: %.2fs %s\n", NowMicros() / 1e6, what);
    }
}

extern "C" void d3_startup_add(int counter, double seconds, long long bytes)
{
    if (counter < 0 || counter >= D3_STARTUP_COUNTERS)
    {
        return;
    }
    g_counters[counter].count++;
    g_counters[counter].micros += static_cast<long long>(seconds * 1e6);
    g_counters[counter].bytes += bytes;
}

extern "C" void d3_startup_totals(long long count[D3_STARTUP_COUNTERS], long long micros[D3_STARTUP_COUNTERS],
                                  long long bytes[D3_STARTUP_COUNTERS])
{
    for (int i = 0; i < D3_STARTUP_COUNTERS; i++)
    {
        count[i] = g_counters[i].count.load(std::memory_order_relaxed);
        micros[i] = g_counters[i].micros.load(std::memory_order_relaxed);
        bytes[i] = g_counters[i].bytes.load(std::memory_order_relaxed);
    }
}

extern "C" void d3_startup_pumped(void)
{
    g_lastPumpMicros = NowMicros();
}

extern "C" void d3_startup_keepalive(void)
{
    if (!MainThread() || !d3_window_sdl())
    {
        return;
    }
    const long long now = NowMicros();
    if (now - g_lastPumpMicros.load() < 100000)
    {
        return;
    }
    g_lastPumpMicros = now;
    g_keepalives++;
    SDL_PumpEvents();
    if (g_firstFrameMicros.load() < 0)
    {
        // Closing the window before the game has shown anything ends it there: nothing has
        // been played to save, and the game would only see the request once it has loaded.
        SDL_Event e;
        if (SDL_PeepEvents(&e, 1, SDL_PEEKEVENT, SDL_QUIT, SDL_QUIT) > 0)
        {
            fprintf(stderr, "startup: %.1fs: the window was closed while starting\n", now / 1e6);
            fflush(stderr);
            _exit(0);
        }
        d3_loading_frame(now / 1e6);
    }
}

extern "C" void d3_startup_frame(void)
{
    long long expected = -1;
    const long long now = NowMicros();
    if (g_firstFrameMicros.compare_exchange_strong(expected, now))
    {
        char work[256];
        Snapshot none = {};
        Describe(Take(), none, work, sizeof work);
        fprintf(stderr, "startup: first frame at %.2fs (%s; window kept alive %lld times)\n", now / 1e6, work,
                g_keepalives.load());
    }
    // Ten seconds of drawing after the first frame: the title screen is up, so the mods'
    // settings this start used are good ones (src/host/mod_settings.cpp's safe start).
    static std::atomic<bool> s_ok{false};
    if (!s_ok.load(std::memory_order_relaxed) && now - g_firstFrameMicros.load() >= 10000000 && !s_ok.exchange(true))
    {
        d3_mods_started_ok();
    }
}
