// The frame-pacing log (frame_log.h).
#include "host/frame_log.h"
#include "host/game_clock.h"
#include "host/startup.h"
#include "compat/d3_mod_settings.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" int d3_vsync(void);              // src/gfx/null/nvn_null.cpp
extern "C" int d3_present_cap(void);        // the same: frames a second presenting is paced to, 0 for none
extern "C" int d3_window_refresh(void);     // src/host/window.cpp: the display's refresh rate, 0 when unknown

namespace {

const double kWindowSeconds = 10;           // a line this often
const double kSummarySeconds = 60;          // the summary since it was turned on this often
const int kListedPerWindow = 10;            // stutter lines in one window, at most
const int kRecent = 120;                    // frames the "typical" (median) frame time is taken over
const int kBins = 10000;                    // session percentiles: 0.1 ms bins up to 1 s
const int kWorst = 5;

// The frame lengths counted in the summary, in ms: 120, 60, 30, 20 and 10 frames a second,
// with 5% to spare so that a display's steady 60 counts as 60.
const double kBuckets[] = {8.75, 17.5, 35, 52.5, 105};
const char * const kBucketRates[] = {"120+", "60+", "30+", "20+", "10+", "under 10"};
const int kBucketCount = sizeof kBuckets / sizeof kBuckets[0] + 1;

// Lines are written by a thread of their own, each in one fwrite: stderr is unbuffered, and
// fprintf to it from the presenting thread wrote a character at a time, which slowed the
// next frame enough to show up as a stutter of its own (PR 87's test on Windows).
// Never destroyed: destroying the condition variable while the writer waits on it hangs a
// process that ends with exit().
std::mutex & g_queueLock = *new std::mutex;
std::mutex & g_writeLock = *new std::mutex;
std::condition_variable & g_queued = *new std::condition_variable;
std::string & g_queue = *new std::string;

void WriteQueued()
{
    std::lock_guard<std::mutex> writing(g_writeLock);    // keeps the lines in order with Drain
    std::string lines;
    {
        std::lock_guard<std::mutex> lock(g_queueLock);
        lines.swap(g_queue);
    }
    if (!lines.empty())
    {
        fwrite(lines.data(), 1, lines.size(), stderr);
        fflush(stderr);
    }
}

void Writer()
{
    for (;;)
    {
        {
            std::unique_lock<std::mutex> lock(g_queueLock);
            g_queued.wait(lock, [] { return !g_queue.empty(); });
        }
        WriteQueued();
    }
}

void Emit(const char * format, ...)
{
    static std::once_flag s_started;
    std::call_once(s_started, [] { std::thread(Writer).detach(); });
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    {
        std::lock_guard<std::mutex> lock(g_queueLock);
        g_queue += line;
    }
    g_queued.notify_one();
}

// Writes what is queued now, on this thread (at exit, which does not wait for the writer).
void Drain()
{
    WriteQueued();
}

struct Work {
    long long count[D3_STARTUP_COUNTERS], micros[D3_STARTUP_COUNTERS], bytes[D3_STARTUP_COUNTERS];
};

Work TakeWork()
{
    Work w;
    d3_startup_totals(w.count, w.micros, w.bytes);
    return w;
}

// "2 pipelines made in 31 ms, 1 shader in 2 ms, 3 files opened, 1.2 MB read", or "" when
// nothing was.
void DescribeWork(const Work & now, const Work & before, char * out, size_t size)
{
    out[0] = 0;
    size_t at = 0;
    auto add = [&](const char * format, auto... args) {
        if (at < size)
        {
            at += snprintf(out + at, size - at, "%s", at ? ", " : "");
        }
        if (at < size)
        {
            at += snprintf(out + at, size - at, format, args...);
        }
    };
    auto n = [&](int c) { return now.count[c] - before.count[c]; };
    auto ms = [&](int c) { return (now.micros[c] - before.micros[c]) / 1000.0; };
    if (long long p = n(D3_STARTUP_PIPELINES))
    {
        add("%lld pipeline%s made in %.0f ms", p, p == 1 ? "" : "s", ms(D3_STARTUP_PIPELINES));
    }
    if (long long s = n(D3_STARTUP_SHADERS))
    {
        add("%lld shader%s made in %.0f ms", s, s == 1 ? "" : "s", ms(D3_STARTUP_SHADERS));
    }
    if (long long f = n(D3_STARTUP_OPENS))
    {
        add("%lld file%s opened", f, f == 1 ? "" : "s");
    }
    const long long bytes = now.bytes[D3_STARTUP_READS] - before.bytes[D3_STARTUP_READS];
    if (bytes > 0)
    {
        add("%.1f MB read in %.0f ms", bytes / 1e6, ms(D3_STARTUP_READS));
    }
}

struct Worst {
    double ms, at;
};

struct State {
    bool on = false;
    bool ended = false;             // the game is closing: stays off
    double last = 0;                // when the previous frame was shown, 0 before the first
    float recent[kRecent];
    int recentCount = 0, recentNext = 0;
    Work frameWork;                 // at the previous frame

    // The current 10 seconds.
    double windowStart = 0;
    std::vector<float> windowMs;
    double windowGame = 0, windowGpu = 0;
    int windowStutters = 0, windowUnlisted = 0;
    Work windowWork;

    // Since the log was turned on.
    double sessionStart = 0, lastSummary = 0;
    long long frames = 0, stutters = 0;
    unsigned bins[kBins + 1];
    long long buckets[kBucketCount];
    Worst worst[kWorst];
};

std::mutex g_lock;
State g_state;

double NowSeconds()
{
    return d3_startup_seconds();
}

double Median(const float * values, int count)
{
    float copy[kRecent];
    memcpy(copy, values, sizeof(float) * count);
    std::nth_element(copy, copy + count / 2, copy + count);
    return copy[count / 2];
}

// The time under which <fraction> of the session's frames were shown, from the 0.1 ms bins.
double SessionPercentile(const State & s, double fraction)
{
    const long long want = static_cast<long long>(fraction * s.frames + 0.5);
    long long seen = 0;
    for (int i = 0; i <= kBins; i++)
    {
        seen += s.bins[i];
        if (seen >= want && seen > 0)
        {
            return (i + 1) / 10.0;
        }
    }
    return kBins / 10.0;
}

void Summary(const State & s, double now, const char * why)
{
    if (s.frames == 0)
    {
        return;
    }
    const double span = now - s.sessionStart;
    char worst[160] = "";
    size_t at = 0;
    for (int i = 0; i < kWorst && s.worst[i].ms > 0 && at < sizeof worst; i++)
    {
        at += snprintf(worst + at, sizeof worst - at, "%s%.1f ms at %.1f s", i ? ", " : "", s.worst[i].ms, s.worst[i].at);
    }
    Emit(
            "frames: %s: %.1f s, %lld frames, %.1f a second; median %.1f ms, 99%% under %.1f ms, 99.9%% under %.1f ms; "
            "%lld stutter%s; slowest %s\n",
            why, span, s.frames, span > 0 ? s.frames / span : 0.0, SessionPercentile(s, 0.5), SessionPercentile(s, 0.99),
            SessionPercentile(s, 0.999), s.stutters, s.stutters == 1 ? "" : "s", worst);
    char counts[256];
    at = 0;
    for (int i = 0; i < kBucketCount && at < sizeof counts; i++)
    {
        if (i == 0)
        {
            at += snprintf(counts + at, sizeof counts - at, "under %g ms (%s a second) %lld", kBuckets[0], kBucketRates[0],
                           s.buckets[0]);
        }
        else if (i == kBucketCount - 1)
        {
            at += snprintf(counts + at, sizeof counts - at, ", %g ms or more (%s) %lld", kBuckets[i - 1], kBucketRates[i],
                           s.buckets[i]);
        }
        else
        {
            at += snprintf(counts + at, sizeof counts - at, ", %g-%g ms (%s) %lld", kBuckets[i - 1], kBuckets[i], kBucketRates[i],
                           s.buckets[i]);
        }
    }
    Emit( "frames: frames by length: %s\n", counts);
}

void WindowLine(State & s, double now)
{
    const size_t n = s.windowMs.size();
    if (n == 0)
    {
        return;
    }
    std::vector<float> sorted = s.windowMs;
    std::sort(sorted.begin(), sorted.end());
    const double span = now - s.windowStart;
    double total = 0;
    for (float ms : sorted)
    {
        total += ms;
    }
    const double game = 1000 * s.windowGame / n, gpu = 1000 * s.windowGpu / n;
    const double waiting = std::max(0.0, total / n - game - gpu);
    char work[256];
    const Work nowWork = TakeWork();
    DescribeWork(nowWork, s.windowWork, work, sizeof work);
    Emit(
            "frames: %.1f s: %zu frames, %.1f a second; median %.1f ms, 99%% under %.1f ms, slowest %.1f ms; %d stutter%s; "
            "a frame: game %.1f ms, GPU %.1f ms, waiting %.1f ms%s%s\n",
            span, n, span > 0 ? n / span : 0.0, sorted[n / 2], sorted[std::min(n - 1, n * 99 / 100)], sorted[n - 1],
            s.windowStutters, s.windowStutters == 1 ? "" : "s", game, gpu, waiting, work[0] ? "; meanwhile " : "", work);
    if (s.windowUnlisted)
    {
        Emit( "frames: %d more stutter%s in those %.1f s not listed\n", s.windowUnlisted,
                s.windowUnlisted == 1 ? "" : "s", span);
    }
    char clock[320];
    if (d3_game_clock_line(clock, sizeof clock))
    {
        Emit("%s\n", clock);
    }
    s.windowStart = now;
    s.windowMs.clear();
    s.windowGame = s.windowGpu = 0;
    s.windowStutters = s.windowUnlisted = 0;
    s.windowWork = nowWork;
}

void TurnOn(State & s, double now, const char * renderer, int width, int height)
{
    s = State();
    s.on = true;
    s.last = now;
    s.windowStart = s.sessionStart = s.lastSummary = now;
    s.windowMs.reserve(2048);
    memset(s.bins, 0, sizeof s.bins);
    memset(s.buckets, 0, sizeof s.buckets);
    memset(s.worst, 0, sizeof s.worst);
    s.frameWork = s.windowWork = TakeWork();
    char discard[8];
    d3_game_clock_line(discard, sizeof discard);   // start the "clock:" counts afresh
    const int cap = d3_present_cap(), refresh = d3_window_refresh();
    char capText[32], refreshText[32];
    snprintf(capText, sizeof capText, cap ? "%d" : "none", cap);
    snprintf(refreshText, sizeof refreshText, refresh ? "%d Hz" : "unknown", refresh);
    Emit(
            "frames: pacing log on at %.1f s (%s, vsync %s, frame cap %s, display %s, drawing at %dx%d); a line every "
            "%.0f s, each stutter as it happens\n",
            now, renderer ? renderer : "?", d3_vsync() ? "on" : "off", capText, refreshText, width, height, kWindowSeconds);
}

void TurnOff(State & s, double now)
{
    WindowLine(s, now);
    Summary(s, now, "since turned on");
    Emit( "frames: pacing log off at %.1f s\n", now);
    s.on = false;
}

bool Wanted()
{
    static const char * env = getenv("D3_FRAME_LOG");
    return env && *env ? atoi(env) != 0 : d3_mod_on("frame_log") != 0;
}

void Frame(State & s, double now, double game, double gpu)
{
    const double ms = (now - s.last) * 1000;
    s.last = now;
    const Work work = TakeWork();
    const double typical = s.recentCount >= 30 ? Median(s.recent, s.recentCount) : 0;
    if (typical > 0 && ms > 2 * typical && ms > typical + 8)
    {
        s.windowStutters++;
        s.stutters++;
        if (s.windowStutters <= kListedPerWindow)
        {
            char what[256];
            DescribeWork(work, s.frameWork, what, sizeof what);
            const double waiting = std::max(0.0, ms - 1000 * (game + gpu));
            Emit( "frames: stutter at %.2f s: %.1f ms (typical %.1f ms; game %.1f ms, GPU %.1f ms, waiting %.1f ms)%s%s%s\n",
                    now, ms, typical, 1000 * game, 1000 * gpu, waiting, what[0] ? "; during it " : "", what,
                    ms >= 1000 ? "; over a second: loading, or the window was held" : "");
        }
        else
        {
            s.windowUnlisted++;
        }
    }
    s.frameWork = work;
    s.recent[s.recentNext] = static_cast<float>(ms);
    s.recentNext = (s.recentNext + 1) % kRecent;
    s.recentCount = std::min(s.recentCount + 1, kRecent);

    s.windowMs.push_back(static_cast<float>(ms));
    s.windowGame += game;
    s.windowGpu += gpu;

    s.frames++;
    s.bins[std::min(kBins, static_cast<int>(ms * 10))]++;
    int bucket = 0;
    while (bucket < kBucketCount - 1 && ms >= kBuckets[bucket])
    {
        bucket++;
    }
    s.buckets[bucket]++;
    for (int i = 0; i < kWorst; i++)
    {
        if (ms > s.worst[i].ms)
        {
            memmove(&s.worst[i + 1], &s.worst[i], sizeof(Worst) * (kWorst - 1 - i));
            s.worst[i] = {ms, now};
            break;
        }
    }

    if (now - s.windowStart >= kWindowSeconds)
    {
        WindowLine(s, now);
    }
    if (now - s.lastSummary >= kSummarySeconds)
    {
        s.lastSummary = now;
        Summary(s, now, "since turned on");
    }
}

}  // namespace

extern "C" void d3_frame_log_frame_at(double now, const char * renderer, int width, int height, double game, double gpu)
{
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_state.ended)
    {
        return;     // frames shown while the game closes would turn it on again
    }
    const bool wanted = Wanted();
    if (wanted && !g_state.on)
    {
        TurnOn(g_state, now, renderer, width, height);
    }
    else if (!wanted && g_state.on)
    {
        TurnOff(g_state, now);
    }
    else if (wanted)
    {
        Frame(g_state, now, game, gpu);
    }
}

extern "C" void d3_frame_log_frame(const char * renderer, int width, int height, double game, double gpu)
{
    d3_frame_log_frame_at(NowSeconds(), renderer, width, height, game, gpu);
}

extern "C" void d3_frame_log_flush(void)
{
    Drain();
}

extern "C" void d3_frame_log_end(void)
{
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_state.on)
    {
        const double now = NowSeconds();
        WindowLine(g_state, now);
        Summary(g_state, now, "at exit");
        g_state.on = false;
    }
    g_state.ended = true;
    Drain();
}
