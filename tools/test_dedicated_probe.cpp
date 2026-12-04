// SPDX-License-Identifier: GPL-3.0-or-later
#include "host/dedicated_probe.h"
#include <cassert>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    assert(argc == 2);
    char option[] = "--dedicated-probe";
    char *args[] = {argv[0], option, nullptr};
    assert(!d3_probe_prepare(1, args));

    // Run each case as its own process; the game does this once at startup.
    if (std::strcmp(argv[1], "bad-save") == 0)
    {
        assert(!d3_probe_prepare(2, args));
        return 0;
    }

    assert(d3_probe_prepare(2, args));
    assert(std::strcmp(std::getenv("D3_HEADLESS"), "1") == 0);
    assert(d3_probe_poll() == -1);

    if (std::strcmp(argv[1], "player") == 0)
    {
        d3_probe_tick(1, 1);
        assert(d3_probe_poll() == 1);
        return 0;
    }
    if (std::strcmp(argv[1], "failed-world") == 0)
    {
        d3_probe_world(0);
        assert(d3_probe_poll() == 1);
        return 0;
    }
    assert(std::strcmp(argv[1], "pass") == 0);
    d3_probe_tick(300, 0);
    assert(d3_probe_poll() == -1);
    d3_probe_world(1);
    for (unsigned tick = 301; tick < 421; ++tick)
        d3_probe_tick(tick, 0);
    assert(d3_probe_poll() == -1);
    d3_probe_tick(421, 0);
    assert(d3_probe_poll() == 0);
}
