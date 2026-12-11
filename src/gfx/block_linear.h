// The Switch GPU's block-linear texture layout: rows of 64-byte by 8-row tiles (GOBs),
// stacked into blocks of up to 16 GOBs. Shared by the Vulkan and Metal drivers and the
// controller-icon mod, which all read or write textures in this layout (and by
// tools/port10/texture.py's _block_height, which writes it).
#pragma once

#include <stddef.h>

// How many GOBs high one block is, for a level `rows` high (texel rows, or block rows
// for a compressed format) of a texture whose first level is `baseRows` high.
//
// The first level's block is the one NVN picks and the game's texture packages record:
// 16 GOBs, halved while the texture is at most two thirds of a block high. This matches
// the layout word of every 2D and cube texture of the Switch's 2.7.7. Rounding up to
// the next power of two instead (as before) gives a block twice too high for 36 of them,
// such as the 512x280 and 512x292 BC1 lightmaps of the Northern Highlands, and reads the
// padding as picture: a black block in the lightmap and a dark band on the ground
// (issue 231). Every later level halves its block while the level fits in half of one.
inline size_t BlockLinearBlockHeight(size_t rows, size_t baseRows)
{
    size_t blockHeight = 16;
    while (blockHeight > 1 && 3 * baseRows <= 16 * blockHeight)
    {
        blockHeight /= 2;
    }
    while (blockHeight > 1 && (rows + 7) / 8 <= blockHeight / 2)
    {
        blockHeight /= 2;
    }
    return blockHeight;
}
