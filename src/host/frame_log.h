// The frame-pacing log: an opt-in record of how evenly frames are shown, for bug reports
// about stutter. Off unless the frame_log setting (Options > Video > Frame pacing log) is on;
// D3_FRAME_LOG=1 or 0 when starting the game overrides the setting.
//
// Everything goes to the game's own output (logs/d3.log in a release), as "frames:" lines,
// written a line at a time by a thread of their own so the presenting thread never waits:
//   - one when it turns on, with the renderer, vsync, the frame cap, the display's refresh
//     rate and the size drawn;
//   - one every 10 seconds: frames a second, the median, 99th percentile and slowest frame,
//     the stutters, how a frame's time splits between the game's work, the GPU and waiting,
//     and the shaders and pipelines made and files read meanwhile;
//   - one for each stutter (a frame over twice the recent median and 8 ms over it), with what
//     was made or read during that frame; at most 10 every 10 seconds;
//   - a summary since it was turned on every minute, when it is turned off and when the game
//     closes: percentiles, the slowest frames and a count of frames by length.
// Times are seconds since the game started, as in the log's "startup:" lines. Nothing in it
// names the player, the computer or a folder.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// A frame was just shown (the renderer's present, after any pacing). <renderer> names it
// ("Vulkan", "Metal"), <width> x <height> is the size the game drew at, <game> the seconds
// from the previous present to this one starting (the game's own work) and <gpu> the
// seconds this present waited for the GPU. Called from the presenting thread.
void d3_frame_log_frame(const char * renderer, int width, int height, double game, double gpu);
// The same, at <now> seconds since the start (tools/test_frame_log.cpp).
void d3_frame_log_frame_at(double now, const char * renderer, int width, int height, double game, double gpu);
// The game is closing: logs the summary if the log is on, writes out every line still queued
// and keeps the log off from then on. Any thread.
void d3_frame_log_end(void);
// Writes out the lines queued so far (they are written on a thread of their own). Any thread.
void d3_frame_log_flush(void);

#ifdef __cplusplus
}
#endif
