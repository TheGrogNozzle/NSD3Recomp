// A PS4 sound bank's ATRAC9 sample as 16-bit PCM (src/audio/atrac9_bank.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

// One sample's data (its superframes), with the four configuration bytes of the bank's
// chunk 9 (after its block size). `frames` is the sample's frame count from the bank (0: all
// that decode). The PCM, interleaved, is allocated with `alloc` and its frame count set;
// false (and nothing allocated) if the sample does not decode.
bool d3_atrac9_decode(const uint8_t * data, unsigned size, int channels, const unsigned char config[4], unsigned frames,
                      void * (*alloc)(size_t), void (*release)(void *), int16_t ** pcm, unsigned * pcmFrames);
