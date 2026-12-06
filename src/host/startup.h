// What the game does while it starts, and keeping the window alive meanwhile.
//
// Until the game's main loop runs, nothing handles the window's messages: Windows marks a
// window whose thread has not looked at its messages for 5 seconds as Not Responding.
// Slow work on the main thread (opening and reading files, making shaders and pipelines)
// calls d3_startup_keepalive, which handles them every tenth of a second.
//
// A watchdog thread logs ("startup:" lines) when the main thread has not handled the
// window's messages for 2 seconds or more, with what it did meanwhile, and the time of
// the first frame shown.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum {
    D3_STARTUP_OPENS,       // files opened
    D3_STARTUP_READS,       // file reads (bytes)
    D3_STARTUP_SHADERS,     // GPU shader modules made
    D3_STARTUP_PIPELINES,   // GPU pipeline states made
    D3_STARTUP_COUNTERS
};

// Starts the clock and the watchdog (main, first thing).
void d3_startup_begin(void);
// Seconds since d3_startup_begin.
double d3_startup_seconds(void);
// Logs a step of the start ("startup: 1.23s <what>"), before the first frame only.
void d3_startup_mark(const char * what);
// Counts work: one more of <counter>, which took <seconds> and moved <bytes>. Any thread.
void d3_startup_add(int counter, double seconds, long long bytes);
// The window's messages were just handled (d3_window_pump). Main thread.
void d3_startup_pumped(void);
// Handles the window's pending messages if nothing has for a tenth of a second, and until
// the game's first frame shows the renderer's loading screen (and ends the process if the
// window was closed). Does nothing off the main thread. The messages stay queued for
// d3_window_pump.
void d3_startup_keepalive(void);
// A frame was shown.
void d3_startup_frame(void);
// Everything counted by d3_startup_add so far, for each counter: how many, the microseconds
// they took and the bytes they moved (the frame-pacing log, src/host/frame_log.cpp). Any thread.
void d3_startup_totals(long long count[D3_STARTUP_COUNTERS], long long micros[D3_STARTUP_COUNTERS],
                       long long bytes[D3_STARTUP_COUNTERS]);

#ifdef __cplusplus
}
#endif
