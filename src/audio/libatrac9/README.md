# LibAtrac9

An ATRAC9 decoder by Alex Barney (MIT License, see LICENSE), copied unchanged from
https://github.com/Thealexbarney/LibAtrac9 (C/src, commit efca2e3af35562a09a9bb6deed90e45b4b824dc4).

The sound host (src/audio/fmod_host.cpp) decodes the PS4's sound banks with it, as the game reads
them from the PS4's own archives, so the setup no longer converts them.
