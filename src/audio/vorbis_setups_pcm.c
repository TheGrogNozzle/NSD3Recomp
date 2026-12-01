// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone PCM profile. Ogg streams still carry their own headers; a bank
// requiring an FMOD Vorbis setup ID is unsupported and fails to decode cleanly.
struct D3VorbisSetup { unsigned id, size; const unsigned char *data; };
const struct D3VorbisSetup d3_vorbis_setups[1] = {{0, 0, 0}};
const unsigned d3_vorbis_setup_count = 0;
