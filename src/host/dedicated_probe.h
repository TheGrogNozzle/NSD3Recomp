#pragma once

bool d3_probe_prepare(int argc, char ** argv);
// -1 while running, 0 on verified success, 1 on failure.
int d3_probe_poll();

// Game-only observation hooks. A snapshot of the player list is taken before
// reporting each simulation tick, not inferred from a headless window.
void d3_probe_world(int ok);
void d3_probe_tick(unsigned int tick, int has_player);
