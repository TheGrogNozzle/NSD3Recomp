// Checks the frame-pacing log (src/host/frame_log.cpp) with made-up frames: nothing is logged
// while it is off, the line when it turns on, a stutter and what was made during it, the
// 10-second lines, the cap of 10 stutter lines in 10 seconds, the summary when it is turned
// off and at exit, that it turns on again cleanly, and that it stays off once the game closes. No game files are needed:
//
//   c++ -std=c++17 -g -fsanitize=address,undefined -I src tools/test_frame_log.cpp src/host/frame_log.cpp src/host/game_clock.cpp
//       -pthread -o build/test_frame_log && build/test_frame_log
#include "host/frame_log.h"
#include "host/startup.h"

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#define unsetenv(name) _putenv_s(name, "")    // MinGW has no unsetenv
#endif
#include <string.h>
#include <unistd.h>

#include <string>

// What frame_log.cpp asks the rest of the port.
static long long g_count[D3_STARTUP_COUNTERS], g_micros[D3_STARTUP_COUNTERS], g_bytes[D3_STARTUP_COUNTERS];
static bool g_on;
static double g_now;
extern "C" void d3_startup_totals(long long count[], long long micros[], long long bytes[])
{
    memcpy(count, g_count, sizeof g_count);
    memcpy(micros, g_micros, sizeof g_micros);
    memcpy(bytes, g_bytes, sizeof g_bytes);
}
extern "C" double d3_startup_seconds(void) { return g_now; }
extern "C" int d3_vsync(void) { return 1; }
extern "C" int d3_present_cap(void) { return 0; }
extern "C" int d3_window_refresh(void) { return 144; }
extern "C" int d3_mod_on(const char * name) { return strcmp(name, "frame_log") == 0 && g_on; }

static int g_failed;
static void Check(bool ok, const char * what)
{
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    g_failed += !ok;
}

static std::string g_path;
static long g_read;

// What was logged since the last call.
static std::string Logged()
{
    d3_frame_log_flush();
    fflush(stderr);
    FILE * f = fopen(g_path.c_str(), "rb");
    fseek(f, g_read, SEEK_SET);
    std::string text;
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, f)) > 0)
    {
        text.append(buffer, n);
    }
    g_read += static_cast<long>(text.size());
    fclose(f);
    fputs(text.c_str(), stdout);
    return text;
}

static int Count(const std::string & text, const char * what)
{
    int n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
    {
        n++;
    }
    return n;
}

static void Frames(int n, double ms)
{
    for (int i = 0; i < n; i++)
    {
        g_now += ms / 1000;
        d3_frame_log_frame("Vulkan", 1920, 1080, ms * 0.6 / 1000, ms * 0.2 / 1000);
    }
}

int main()
{
    unsetenv("D3_FRAME_LOG");
    char path[] = "/tmp/test_frame_log_XXXXXX";
    close(mkstemp(path));
    g_path = path;
    freopen(path, "w", stderr);
    g_now = 5;

    Frames(1000, 16.7);
    Check(Logged().empty(), "nothing logged while off");

    g_on = true;
    Frames(1, 16.7);
    std::string text = Logged();
    Check(text.find("frames: pacing log on at") != std::string::npos && text.find("Vulkan, vsync on, frame cap none, display 144 Hz, "
                                                                                    "drawing at 1920x1080") != std::string::npos,
          "the line when it turns on");

    Frames(100, 16.7);
    g_count[D3_STARTUP_PIPELINES] += 2;
    g_micros[D3_STARTUP_PIPELINES] += 31000;
    g_bytes[D3_STARTUP_READS] += 1200000;
    Frames(1, 48.0);
    text = Logged();
    Check(Count(text, "frames: stutter at") == 1, "one stutter");
    Check(text.find("48.0 ms (typical 16.7 ms") != std::string::npos, "its length and the typical one");
    Check(text.find("during it 2 pipelines made in 31 ms, 1.2 MB read") != std::string::npos, "what was made during it");

    Frames(1, 25.0);    // slower, but not twice the typical frame
    Check(Logged().find("stutter") == std::string::npos, "a slower frame is not a stutter");

    Frames(500, 16.7);
    text = Logged();
    Check(Count(text, " frames, ") == 1 && text.find("1 stutter;") != std::string::npos, "the 10-second line");
    Check(text.find("meanwhile 2 pipelines made") != std::string::npos, "the work in those 10 seconds");

    for (int i = 0; i < 15; i++)
    {
        Frames(30, 16.7);
        Frames(1, 60.0);
    }
    Frames(200, 16.7);
    text = Logged();
    Check(Count(text, "frames: stutter at") == 10, "at most 10 stutter lines in 10 seconds");
    Check(text.find("5 more stutters in those") != std::string::npos, "the rest counted");

    Frames(1, 1500.0);
    Check(Logged().find("over a second") != std::string::npos, "a frame over a second says so");

    Frames(3000, 16.7);     // past a minute: the summary
    text = Logged();
    Check(text.find("frames: since turned on:") != std::string::npos && text.find("frames by length:") != std::string::npos,
          "the summary every minute");
    Check(text.find("8.75-17.5 ms (60+) 3445,") != std::string::npos, "a steady 60 counted as 60 a second");
    Check(text.find("slowest 1500.0 ms at") != std::string::npos, "the slowest frame in the summary");
    Check(text.find("median 16.7 ms") != std::string::npos || text.find("median 16.8 ms") != std::string::npos,
          "the summary's median");

    g_on = false;
    Frames(1, 16.7);
    text = Logged();
    Check(text.find("frames: pacing log off at") != std::string::npos && text.find("since turned on") != std::string::npos,
          "turned off: the summary, then off");
    Frames(100, 16.7);
    Check(Logged().empty(), "nothing while off again");

    g_on = true;
    Frames(50, 8.0);
    d3_frame_log_end();
    text = Logged();
    Check(Count(text, "pacing log on at") == 1 && text.find("frames: at exit: ") != std::string::npos
              && text.find("49 frames") != std::string::npos,
          "on again counts afresh; the summary at exit");
    Frames(100, 8.0);
    d3_frame_log_end();
    Check(Logged().empty(), "nothing after the exit summary, though frames are still shown");
    Check(text.find("/home") == std::string::npos && text.find("Users") == std::string::npos, "no folders in the log");

    unlink(path);
    printf("%s\n", g_failed ? "SOME FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
