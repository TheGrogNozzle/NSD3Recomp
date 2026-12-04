// SPDX-License-Identifier: GPL-3.0-or-later
#include "dedicated_probe.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace {
using Clock = std::chrono::steady_clock;
Clock::time_point g_deadline;
std::atomic<int> g_result{-1};
std::atomic<bool> g_world{false};
unsigned int g_first_tick = 0;
bool g_started = false; // touched only on the game simulation thread

void finish(int code, const char * reason)
{
    int running = -1;
    if (g_result.compare_exchange_strong(running, code))
        std::fprintf(stderr, "dedicated probe: %s\n", reason);
}
}

bool d3_probe_prepare(int argc, char ** argv)
{
    namespace fs = std::filesystem;
    if (argc != 2 || std::strcmp(argv[1], "--dedicated-probe") != 0)
    {
        std::fputs("This build runs only with --dedicated-probe.\n", stderr);
        return false;
    }
    const auto * env = std::getenv("D3_SAVE_DIR");
    const fs::path saves = env ? fs::path(env) : fs::path();
    std::error_code ec;
    if (!saves.is_absolute() || fs::is_symlink(saves, ec) ||
        !fs::is_directory(saves, ec) || !fs::is_empty(saves, ec) || ec)
    {
        std::fputs("Set D3_SAVE_DIR to a new, empty scratch directory.\n", stderr);
        return false;
    }
    if (setenv("D3_HEADLESS", "1", 1) != 0 || setenv("SDL_AUDIODRIVER", "dummy", 1) != 0)
        return false;
    // The external runner also has a hard timeout in case startup or teardown blocks.
    g_deadline = Clock::now() + std::chrono::seconds(90);
    return true;
}

void d3_probe_world(int ok)
{
    if (!ok)
        finish(1, "world creation failed");
    else if (!g_world.exchange(true))
        std::fputs("dedicated probe: starting world created\n", stderr);
}

void d3_probe_tick(unsigned int tick, int has_player)
{
    if (has_player)
        finish(1, "unexpected player in server-only world");
    if (!g_world.load())
        return;

    if (!g_started)
    {
        g_first_tick = tick;
        g_started = true;
    }
    else if (tick - g_first_tick >= 120)
    {
        finish(0, "starting world + 120 simulation ticks with zero players");
    }
}

int d3_probe_poll()
{
    if (Clock::now() >= g_deadline)
        finish(1, "timed out waiting for the world and zero-player ticks");
    return g_result.load();
}
